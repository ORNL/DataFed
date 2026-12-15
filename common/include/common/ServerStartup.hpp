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
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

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

/// Writes a new key pair as <cred_dir><prefix>.pub and <cred_dir><prefix>.priv.
/// The private key is readable by its owner only.
inline void writeKeyPair(const std::string &a_cred_dir,
                         const std::string &a_prefix) {
  namespace fs = std::filesystem;
  std::string pub_key, priv_key;
  generateKeys(pub_key, priv_key);

  for (const auto &[suffix, key, perms] :
       {std::tuple<std::string, std::string, fs::perms>{
            ".pub", pub_key,
            fs::perms::owner_read | fs::perms::owner_write |
                fs::perms::group_read | fs::perms::others_read},
        std::tuple<std::string, std::string, fs::perms>{
            ".priv", priv_key,
            fs::perms::owner_read | fs::perms::owner_write}}) {
    std::string fname = a_cred_dir + a_prefix + suffix;
    {
      // Create (or truncate) empty, restrict permissions, then write the key,
      // so the private key is never readable by others.
      std::ofstream create(fname.c_str(), std::ios::trunc);
      if (!create.is_open())
        EXCEPT_PARAM(1, "Could not open file: " << fname);
    }
    std::error_code ec;
    fs::permissions(fname, perms, fs::perm_options::replace, ec);
    if (ec)
      EXCEPT_PARAM(1, "Could not set permissions on " << fname << ": "
                                                      << ec.message());
    std::ofstream outf(fname.c_str(), std::ios::trunc);
    if (!outf.is_open() || !outf.good())
      EXCEPT_PARAM(1, "Could not open file: " << fname);
    outf << key;
    outf.close();
    if (!outf)
      EXCEPT_PARAM(1, "Could not write file: " << fname);
  }
}

/// Generates the server's key pair unless both keys already exist. Returns
/// true when new keys were written.
inline bool writeKeyPairIfMissing(const std::string &a_cred_dir,
                                  const std::string &a_prefix) {
  namespace fs = std::filesystem;
  if (fs::exists(a_cred_dir + a_prefix + ".pub") &&
      fs::exists(a_cred_dir + a_prefix + ".priv")) {
    return false;
  }
  writeKeyPair(a_cred_dir, a_prefix);
  return true;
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
