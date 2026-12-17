// Local private includes
#include "CoreServer.hpp"
// Core server version
#include "Version.hpp"

// Local public includes
#include "common/DynaLog.hpp"
#include "common/ServerStartup.hpp"
#include "common/TraceException.hpp"
#include "common/Util.hpp"
#include "Version.hpp"

// Third party includes
#include <boost/program_options.hpp>

// Standard includes
#include "Config.hpp"
#include "SchemaAPIConfig.hpp"
#include <climits>
#include <fstream>
#include <iostream>
#include <unistd.h>

using namespace std;
using namespace SDMS;
namespace po = boost::program_options;

/** @brief Entry point for Core Server
 *
 * Parses command line options then creates and runs a CoreServer instance.
 */
int main(int a_argc, char **a_argv) {
  global_logger.setSysLog(false);
  global_logger.addStream(std::cerr);
  global_logger.setLevel(LogLevel::INFO);
  LogContext log_context;
  log_context.thread_name = "core_server";
  log_context.thread_id = 0;
  Core::SchemaAPIConfig linkml_schema_config;

  try {

    DL_INFO(log_context, "DataFed core server starting, ver "
                             << core::version::MAJOR << "."
                             << core::version::MINOR << "."
                             << core::version::PATCH);

    Core::Config &config = Core::Config::getInstance();
    string cfg_file;
    string log_file;
    bool gen_keys = false;
    bool gen_keys_if_missing = false;

    // Note: we may want to dynamically choose type at compile time
    // based on underlying type of LogLevel enum
    unsigned int cfg_log_level = UINT_MAX;

    po::options_description opts("Options");

    opts.add_options()("help,?", "Show help")(
        "version,v", "Show version number")("cred-dir,c",
                                            po::value<string>(&config.cred_dir),
                                            "Server credentials directory")(
        "port,p", po::value<uint32_t>(&config.port), "Service port")(
        "db-url,u", po::value<string>(&config.db_url), "DB url")(
        "db-user,U", po::value<string>(&config.db_user), "DB user name")(
        "db-pass,P", po::value<string>(&config.db_pass), "DB password")(
        "glob-oauth-url", po::value<string>(&config.glob_oauth_url),
        "Globus authorization API base URL")(
        "glob-xfr-url", po::value<string>(&config.glob_xfr_url),
        "Globus transfer API base URL")(
        "linkml-schema-api-url",
         po::value<string>(&linkml_schema_config.base_url),
         "External LinkML schema API base URL (enables LinkML support)")(
        "linkml-schema-api-token",
         po::value<string>(&linkml_schema_config.bearer_token),
         "Bearer token for LinkML schema API authentication")(
        "client-id", po::value<string>(&config.client_id), "Client ID")(
        "client-secret", po::value<string>(&config.client_secret),
        "Client secret")("task-purge-age",
                         po::value<uint32_t>(&config.task_purge_age),
                         "Task purge age (seconds)")(
        "task-purge-per", po::value<uint32_t>(&config.task_purge_period),
        "Task purge period (seconds)")(
        "metrics-per", po::value<uint32_t>(&config.metrics_period),
        "Metrics update period (seconds)")(
        "metrics-purge-per", po::value<uint32_t>(&config.metrics_purge_period),
        "Metrics purge period (seconds)")(
        "metrics-purge-age", po::value<uint32_t>(&config.metrics_purge_age),
        "Metrics purge age (seconds)")(
        "client-threads",
        po::value<uint32_t>(&config.num_client_worker_threads),
        "Number of client worker threads")(
        "task-threads", po::value<uint32_t>(&config.num_task_worker_threads),
        "Number of task worker threads")("cfg", po::value<string>(&cfg_file),
                                         "Use config file for options")(
        "gen-keys", po::bool_switch(&gen_keys),
        "Generate new server keys then exit")(
        "gen-keys-if-missing", po::bool_switch(&gen_keys_if_missing),
        "Generate server keys if none exist, then run")(
        "log-file", po::value<string>(&log_file),
        "Also write the log to this file")(
        "log-level", po::value<unsigned int>(&cfg_log_level), "Set log level");

    // Options not given on the command line or in the config file are taken
    // from these environment variables, the same ones the container scripts
    // used to write into the config file.
    const vector<EnvOption> env_options = {
        {"DATAFED_CRED_DIR", "cred-dir"},
        {"DATAFED_CORE_CLIENT_THREADS", "client-threads"},
        {"DATAFED_CORE_TASK_THREADS", "task-threads"},
        {"DATAFED_DATABASE_USER", "db-user"},
        {"DATAFED_DATABASE_PASSWORD", "db-pass"},
        {"DATAFED_GLOBUS_APP_ID", "client-id"},
        {"DATAFED_GLOBUS_APP_SECRET", "client-secret"},
        {"DATAFED_CORE_LOG_LEVEL", "log-level"},
        {"DATAFED_LINKML_SCHEMA_API_URL", "linkml-schema-api-url"},
        {"DATAFED_LINKML_SCHEMA_API_TOKEN", "linkml-schema-api-token"}};

    try {
      po::variables_map opt_map;
      po::store(po::command_line_parser(a_argc, a_argv).options(opts).run(),
                opt_map);
      po::notify(opt_map);

      if (opt_map.count("help")) {
        // cout << "DataFed Core Server, ver. " << VER_MAJOR << "." <<
        // VER_MAPI_MAJOR << "." << VER_MAPI_MINOR << ":" << VER_CORE << "\n";
        cout << "DataFed Core Server, ver. " << core::version::MAJOR << "."
             << core::version::MINOR << "." << core::version::PATCH << "\n";
        cout << "Usage: datafed-core [options]\n";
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
        cout << "Core Server: " << core::version::MAJOR << "."
             << core::version::MINOR << "." << core::version::PATCH << endl;
        return 0;
      }

      if (cfg_file.size()) {
        ifstream optfile(cfg_file.c_str());
        if (!optfile.is_open())
          EXCEPT_PARAM(CLIENT_ERROR,
                       "Could not open config file: " << cfg_file);

        po::store(po::parse_config_file(optfile, opts, false), opt_map);
        po::notify(opt_map);

        optfile.close();
      }

      // Lowest precedence: environment variables, plus the values the
      // scripts composed from several of them.
      vector<string> env_args = optionsFromEnvironment(env_options, opt_map);
      if (!opt_map.count("db-url")) {
        string db_address = getEnv("DATAFED_DATABASE_IP_ADDRESS_PORT");
        if (!db_address.empty()) {
          string db_name = getEnv("DATAFED_DATABASE_NAME");
          env_args.push_back("--db-url=" + db_address + "/_db/" +
                             (db_name.empty() ? "sdms" : db_name) + "/api/" +
                             to_string(foxx_api::version::MAJOR) + "/");
        }
      }
      if (!opt_map.count("log-file")) {
        string log_dir = getEnv("DATAFED_DEFAULT_LOG_PATH");
        if (!log_dir.empty()) {
          env_args.push_back("--log-file=" + log_dir + "/datafed-core.log");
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

      if (gen_keys) {
        writeKeyPair(config.cred_dir, "datafed-core-key");
        logServerKeyPair(config.cred_dir, "datafed-core-key", true,
                         log_context);
        return 0;
      }

      if (config.client_id.empty() || config.client_secret.empty() ||
          config.db_pass.empty()) {
        DL_ERROR(log_context,
                 "client-id, client-secret and db-pass are required: set them "
                 "in the config file, on the command line, or with "
                 "DATAFED_GLOBUS_APP_ID, DATAFED_GLOBUS_APP_SECRET and "
                 "DATAFED_DATABASE_PASSWORD");
        return 1;
      }

      {
        bool generated = gen_keys_if_missing &&
                         writeKeyPairIfMissing(config.cred_dir,
                                               "datafed-core-key");
        logServerKeyPair(config.cred_dir, "datafed-core-key", generated,
                         log_context);
      }
      warnIfKeyNotPrivate(config.cred_dir + "datafed-core-key.priv",
                          log_context);

      if (linkml_schema_config.isConfigured()) {
        config.schemas["linkml"] = linkml_schema_config;
        DL_INFO(log_context, "LinkML schema engine enabled, API: "
                                 << linkml_schema_config.base_url);
      } else {
        DL_INFO(log_context,
                "LinkML schema engine disabled (no linkml-schema-api-url configured)");
      }

      if (cfg_log_level != UINT_MAX) {
        if (cfg_log_level >=
            static_cast<unsigned int>(LogLevel::LAST_SENTINEL)) {
          DL_ERROR(log_context,
                   "Invalid log level provided, defaulting to INFO");
        } else {
          LogLevel cast_log_level = static_cast<LogLevel>(cfg_log_level);
          std::string str_log_level = "";
          switch (cast_log_level) {
          case LogLevel::CRITICAL:
            str_log_level = "CRITICAL";
            break;
          case LogLevel::ERROR:
            str_log_level = "ERROR";
            break;
          case LogLevel::WARNING:
            str_log_level = "WARNING";
            break;
          case LogLevel::INFO:
            str_log_level = "INFO";
            break;
          case LogLevel::DEBUG:
            str_log_level = "DEBUG";
            break;
          case LogLevel::TRACE:
            str_log_level = "TRACE";
            break;
          case LogLevel::LAST_SENTINEL:
            str_log_level = "INVALID"; // should never be reached
            EXCEPT_PARAM(1, "Unexpected state when setting log level, " +
                                to_string(cfg_log_level));
            break;
          }
          std::string log_message = "Setting log level to " + str_log_level;
          DL_INFO(log_context, log_message);
          global_logger.setLevel(cast_log_level);
        }
      }
    } catch (po::error &e) {
      DL_ERROR(log_context, "Options error: " << e.what());
      return 1;
    }

    // Create and run CoreServer instance. Configuration is held in Config
    // singleton

    Core::Server server(log_context);
    server.run();

  } catch (TraceException &e) {
    DL_ERROR(log_context, "Exception: " << e.toString());
    return 1;
  } catch (exception &e) {
    DL_ERROR(log_context, "Exception: " << e.what());
    return 1;
  }

  return 0;
}
