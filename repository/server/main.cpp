// Local private includes
#include "RepoServer.hpp"
// Repo server version
#include "Version.hpp"

// Local public includes
#define DEF_DYNALOG
#include "common/DynaLog.hpp"
#include "common/ServerStartup.hpp"
#include "common/TraceException.hpp"
#include "common/Util.hpp"

// Third party includes
#include <boost/program_options.hpp>

// Standard includes
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unistd.h>

using namespace std;
using namespace SDMS;
namespace po = boost::program_options;

int main(int a_argc, char **a_argv) {

  global_logger.setLevel(LogLevel::INFO);
  global_logger.setSysLog(false);
  global_logger.addStream(std::cerr);

  LogContext log_context;
  log_context.thread_name = "repo_server";
  log_context.thread_id = 0;

  try {
    DL_INFO(log_context, "DataFed repo server starting, ver "
                             << repository::version::MAJOR << "."
                             << repository::version::MINOR << "."
                             << repository::version::PATCH);

    Repo::Config &config = Repo::Config::getInstance();
    string cfg_file;
    string log_file;
    bool gen_keys = false;
    bool gen_keys_if_missing = false;
    int core_key_wait_seconds = 60;

    po::options_description opts("Options");

    opts.add_options()("help,?", "Show help")(
        "version,v", "Show version number")("cred-dir,c",
                                            po::value<string>(&config.cred_dir),
                                            "Server credentials directory")(
        "port,p", po::value<uint16_t>(&config.port),
        "Service port")("server,s", po::value<string>(&config.core_server),
                        "Core server address")(
        "globus-collection-path,g",
        po::value<string>(&config.globus_collection_path),
        "Path to Globus collection default value is /mnt/datafed-repo")(
        "threads,t", po::value<uint32_t>(&config.num_req_worker_threads),
        "Number of worker threads")("cfg", po::value<string>(&cfg_file),
                                    "Use config file for options")(
        "gen-keys", po::bool_switch(&gen_keys),
        "Generate new server keys then exit")(
        "gen-keys-if-missing", po::bool_switch(&gen_keys_if_missing),
        "Generate server keys if none exist, then run")(
        "log-file", po::value<string>(&log_file),
        "Also write the log to this file")(
        "core-key-wait", po::value<int>(&core_key_wait_seconds),
        "Seconds to wait at startup for the core server's public key to "
        "appear in cred-dir (default 60)");

    // Options not given on the command line or in the config file are taken
    // from these environment variables, the same ones the container scripts
    // used to write into the config file.
    const vector<EnvOption> env_options = {
        {"DATAFED_CRED_DIR", "cred-dir"},
        {"DATAFED_REPO_THREADS", "threads"},
        {"DATAFED_GCS_COLLECTION_BASE_PATH", "globus-collection-path"}};

    try {
      po::variables_map opt_map;
      po::store(po::command_line_parser(a_argc, a_argv).options(opts).run(),
                opt_map);
      po::notify(opt_map);

      if (opt_map.count("help")) {
        cout << "DataFed Repo Server, ver. " << repository::version::MAJOR
             << "." << repository::version::MINOR << "."
             << repository::version::PATCH << "\n";
        cout << "Usage: datafed-repo [options]\n";
        cout << opts << endl;
        return 0;
      }

      if (opt_map.count("version")) {
        cout << "Release Version: " << release::YEAR << "."
             << release::MONTH << "." << release::DAY << "."
             << release::HOUR << "." << release::MINUTE
             << std::endl;
        cout << "Messaging API: " << protocol::version::MAJOR << "."
             << protocol::version::MINOR << "."
             << protocol::version::PATCH << endl;
        cout << "Repo Server: " << repository::version::MAJOR << "."
             << repository::version::MINOR << "." << repository::version::PATCH
             << endl;
        return 0;
      }

      if (cfg_file.size()) {
        ifstream optfile(cfg_file.c_str());
        if (!optfile.is_open())
          EXCEPT_PARAM(1, "Could not open config file: " << cfg_file);

        po::store(po::parse_config_file(optfile, opts, false), opt_map);
        po::notify(opt_map);

        optfile.close();
      }

      // Lowest precedence: environment variables, plus the values the
      // scripts composed from several of them.
      vector<string> env_args = optionsFromEnvironment(env_options, opt_map);
      if (!opt_map.count("server")) {
        string domain = getEnv("DATAFED_DOMAIN");
        if (!domain.empty()) {
          string core_port = getEnv("DATAFED_SERVER_PORT");
          env_args.push_back("--server=tcp://" + domain + ":" +
                             (core_port.empty() ? "7512" : core_port));
        }
      }
      if (!opt_map.count("log-file")) {
        string log_dir = getEnv("DATAFED_DEFAULT_LOG_PATH");
        if (!log_dir.empty()) {
          env_args.push_back("--log-file=" + log_dir + "/datafed-repo.log");
        }
      }
      if (!env_args.empty()) {
        po::store(po::command_line_parser(env_args).options(opts).run(),
                  opt_map);
        po::notify(opt_map);
      }

      addLogFile(log_file, log_context);

      if (config.cred_dir.size() && config.cred_dir.back() != '/') {
        config.cred_dir += "/";
      }

      if (config.globus_collection_path.size() &&
          config.globus_collection_path.back() != '/') {
        config.globus_collection_path += "/";
      }

      if (gen_keys) {
        writeKeyPair(config.cred_dir, "datafed-repo-key");
        logServerKeyPair(config.cred_dir, "datafed-repo-key", true,
                         log_context);
        return 0;
      }

      // The core server's public key must be provided (mounted); it is not
      // downloaded, since an unverified download could be substituted. When
      // the core shares the key volume it may still be writing the key on
      // its first start, so wait for it before giving up.
      if (!waitForFile(config.cred_dir + "datafed-core-key.pub",
                       core_key_wait_seconds, log_context)) {
        DL_ERROR(log_context, "Core server public key not found: "
                                  << config.cred_dir
                                  << "datafed-core-key.pub. Mount the core "
                                     "server's public key there.");
        return 1;
      }

      DL_INFO(log_context,
              "Using core server public key "
                  << config.cred_dir << "datafed-core-key.pub (public key: "
                  << readPublicKey(config.cred_dir + "datafed-core-key.pub")
                  << ")");

      {
        bool generated = gen_keys_if_missing &&
                         writeKeyPairIfMissing(config.cred_dir,
                                               "datafed-repo-key");
        logServerKeyPair(config.cred_dir, "datafed-repo-key", generated,
                         log_context);
      }
      warnIfKeyNotPrivate(config.cred_dir + "datafed-repo-key.priv",
                          log_context);

      while (!config.globus_collection_path.empty()) {
        if (config.globus_collection_path.back() == '/') {
          config.globus_collection_path.pop_back();
        } else {
          break;
        }
      }

    } catch (po::error &e) {
      DL_ERROR(log_context, "Options error: " << e.what());
      return 1;
    }

    Repo::Server server(log_context);

    server.run();

    DL_INFO(log_context, "DataFed repo server exiting");
  } catch (TraceException &e) {
    DL_ERROR(log_context, "Exception: " << e.toString());
    return 1;
  } catch (exception &e) {
    DL_ERROR(log_context, "Exception: " << e.what());
    return 1;
  } catch (...) {
    DL_ERROR(log_context, "Unexpected/unknown exception");
    return 1;
  }

  return 0;
}
