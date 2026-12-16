#ifndef SERVER_STARTUP_HPP
#define SERVER_STARTUP_HPP
#pragma once

// Startup helpers shared by the core and repo servers, so their container
// images can run the server binary directly, without a shell entrypoint to
// generate a config file, create keys or redirect output to a log file.

// Local public includes
#include "common/DynaLog.hpp"
#include "common/TraceException.hpp"
#include "common/Util.hpp"

// Third party includes
#include <boost/program_options.hpp>

// Standard includes
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// POSIX includes
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace SDMS {

/// An environment variable that supplies a program option.
struct EnvOption {
  std::string env_var;
  std::string option;
};

/// Returns the value of an environment variable, or an empty string when it
/// is unset. Empty and unset are treated alike, as the shell scripts did.
inline std::string getEnv(const std::string &a_name) {
  const char *value = std::getenv(a_name.c_str());
  return value ? std::string(value) : std::string();
}

/// Builds "--option=value" arguments for the options that were not already
/// given on the command line or in a config file, taking each value from its
/// environment variable when that is set and not empty. Pass the result to
/// boost::program_options so the values are validated like any other.
inline std::vector<std::string>
optionsFromEnvironment(const std::vector<EnvOption> &a_env_options,
                       const boost::program_options::variables_map &a_given) {
  std::vector<std::string> args;
  for (const auto &env_option : a_env_options) {
    if (a_given.count(env_option.option)) {
      continue;
    }
    std::string value = getEnv(env_option.env_var);
    if (!value.empty()) {
      args.push_back("--" + env_option.option + "=" + value);
    }
  }
  return args;
}

/// Writes a file so that it appears complete or not at all, with exactly the
/// given permission bits: the content goes to a temporary file in the same
/// directory, created with those permissions (never wider, whatever the
/// umask), and is then renamed over the target.
inline void writeFileAtomically(const std::string &a_path,
                                const std::string &a_content, mode_t a_mode) {
  std::string tmp = a_path + ".tmp." + std::to_string(::getpid());
  int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, a_mode);
  if (fd < 0)
    EXCEPT_PARAM(1, "Could not create " << tmp << ": " << std::strerror(errno));
  int err = 0;
  // open() applies the umask; fchmod sets the exact mode (e.g. 0644 for a
  // public key under a restrictive umask).
  if (::fchmod(fd, a_mode) != 0)
    err = errno;
  const char *data = a_content.data();
  size_t left = a_content.size();
  while (!err && left > 0) {
    ssize_t n = ::write(fd, data, left);
    if (n < 0) {
      if (errno != EINTR)
        err = errno;
      continue;
    }
    data += n;
    left -= static_cast<size_t>(n);
  }
  if (!err && ::fsync(fd) != 0)
    err = errno;
  if (::close(fd) != 0 && !err)
    err = errno;
  if (!err && ::rename(tmp.c_str(), a_path.c_str()) != 0)
    err = errno;
  if (err) {
    ::unlink(tmp.c_str());
    EXCEPT_PARAM(1, "Could not write " << a_path << ": " << std::strerror(err));
  }
}

/// Writes a new key pair as <cred_dir><prefix>.pub (0644) and
/// <cred_dir><prefix>.priv (0600), replacing any existing pair. Each file is
/// written atomically; the private key is never readable by others.
inline void writeKeyPair(const std::string &a_cred_dir,
                         const std::string &a_prefix) {
  std::string pub_key, priv_key;
  generateKeys(pub_key, priv_key);
  writeFileAtomically(a_cred_dir + a_prefix + ".priv", priv_key, 0600);
  writeFileAtomically(a_cred_dir + a_prefix + ".pub", pub_key, 0644);
}

/// Generates the server's key pair when neither key exists. Returns true when
/// new keys were written, false when both already exist.
///
/// Generation is serialized with an advisory lock on
/// <cred_dir>.<prefix>.lock (released automatically if the process dies), so
/// two servers starting on the same directory cannot write a mismatched pair.
/// If exactly one of the two keys exists this throws rather than replacing
/// it: peers may still trust the surviving public key, so changing the
/// server's identity must be a deliberate step (e.g. --gen-keys).
inline bool writeKeyPairIfMissing(const std::string &a_cred_dir,
                                  const std::string &a_prefix) {
  namespace fs = std::filesystem;
  const std::string pub = a_cred_dir + a_prefix + ".pub";
  const std::string priv = a_cred_dir + a_prefix + ".priv";
  const std::string lock = a_cred_dir + "." + a_prefix + ".lock";

  // A read-only key directory cannot hold the lock file; that is fine when
  // the keys are already there, which is checked below.
  int lock_fd = ::open(lock.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (lock_fd >= 0) {
    while (::flock(lock_fd, LOCK_EX) != 0 && errno == EINTR) {
    }
  }
  struct LockGuard {
    int fd;
    ~LockGuard() {
      if (fd >= 0)
        ::close(fd); // also releases the flock
    }
  } guard{lock_fd};

  const bool have_pub = fs::exists(pub);
  const bool have_priv = fs::exists(priv);
  if (have_pub && have_priv) {
    return false;
  }
  if (have_pub || have_priv) {
    EXCEPT_PARAM(1, "Only one of " << pub << " and " << priv
                                   << " exists. Restore the missing key, or "
                                      "replace both with --gen-keys and give "
                                      "the new public key to peers.");
  }
  if (lock_fd < 0) {
    EXCEPT_PARAM(1, "Could not create lock file " << lock << ": "
                                                  << std::strerror(errno));
  }
  writeKeyPair(a_cred_dir, a_prefix);
  return true;
}

/// Returns the contents of a public key file without surrounding whitespace,
/// or an empty string if it cannot be read.
inline std::string readPublicKey(const std::string &a_path) {
  std::ifstream in(a_path);
  std::string key((std::istreambuf_iterator<char>(in)),
                  std::istreambuf_iterator<char>());
  const char *space = " \t\r\n";
  key.erase(0, key.find_first_not_of(space));
  key.erase(key.find_last_not_of(space) + 1);
  return key;
}

/// Logs which key pair the server is using, so it is always clear from the
/// log whether a new identity was created or an existing one was loaded. A
/// newly generated pair is logged as a warning, because peers that trusted a
/// previous key must be given the new public key.
inline void logServerKeyPair(const std::string &a_cred_dir,
                             const std::string &a_prefix, bool a_generated,
                             LogContext &a_log_context) {
  const std::string pub = a_cred_dir + a_prefix + ".pub";
  const std::string priv = a_cred_dir + a_prefix + ".priv";
  const std::string key = readPublicKey(pub);
  if (a_generated) {
    DL_WARNING(a_log_context,
               "No existing key pair found: generated a NEW key pair "
                   << pub << " and " << priv << " (public key: " << key
                   << "). Peers must be given this public key.");
  } else if (!std::filesystem::exists(pub) ||
             !std::filesystem::exists(priv)) {
    DL_ERROR(a_log_context,
             "Key pair not found: "
                 << pub << " and " << priv
                 << ". Provide them, or start with --gen-keys-if-missing to "
                    "create a new pair.");
  } else {
    DL_INFO(a_log_context, "Using existing key pair "
                               << pub << " and " << priv
                               << " (public key: " << key << ")");
  }
}

/// Logs a warning if a private key file can be read by its group or by other
/// users (for example a key created by an older release or copied in with a
/// permissive umask). The file is not changed: it is often a bind mount of a
/// host file whose permissions the operator manages.
inline void warnIfKeyNotPrivate(const std::string &a_path,
                                LogContext &a_log_context) {
  namespace fs = std::filesystem;
  std::error_code ec;
  fs::perms perms = fs::status(a_path, ec).permissions();
  if (ec)
    return;
  if ((perms & (fs::perms::group_all | fs::perms::others_all)) !=
      fs::perms::none) {
    DL_WARNING(a_log_context,
               "Private key " << a_path
                              << " is readable by other users; restrict it "
                                 "with: chmod 600 "
                              << a_path);
  }
}

/// Waits up to a_timeout_seconds for a file to appear, e.g. a key that another
/// server writes to a shared volume when it first starts. Returns whether the
/// file exists.
inline bool waitForFile(const std::string &a_path, int a_timeout_seconds,
                        LogContext &a_log_context) {
  if (std::filesystem::exists(a_path))
    return true;
  DL_INFO(a_log_context, "Waiting up to " << a_timeout_seconds << "s for "
                                          << a_path);
  for (int waited = 0; waited < a_timeout_seconds; ++waited) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    if (std::filesystem::exists(a_path))
      return true;
  }
  return false;
}

/// Adds a log file to the global logger, in addition to stderr. Creates the
/// directory if needed. If the file cannot be opened the server keeps logging
/// to stderr only, so a read-only or missing log mount does not stop it.
inline void addLogFile(const std::string &a_path, LogContext &a_log_context) {
  static std::ofstream log_file;
  if (a_path.empty() || log_file.is_open()) {
    return;
  }
  std::error_code ec;
  std::filesystem::path path(a_path);
  if (path.has_parent_path()) {
    std::filesystem::create_directories(path.parent_path(), ec);
  }
  log_file.open(a_path, std::ios::out | std::ios::app);
  if (!log_file.is_open()) {
    DL_WARNING(a_log_context, "Could not open log file "
                                  << a_path << ", logging to stderr only");
    return;
  }
  global_logger.addStream(log_file);
  DL_INFO(a_log_context, "Logging to " << a_path);
}

} // namespace SDMS

#endif // SERVER_STARTUP_HPP
