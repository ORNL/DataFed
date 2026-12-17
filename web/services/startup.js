/**
 * Startup helpers that let datafed-ws run directly as the container's process,
 * without a shell entrypoint: settings from the DATAFED_* environment
 * variables, a log file, and the location of the core server's public key.
 */

import fs from "fs";
import path from "path";

/**
 * Builds configuration sections, in the layout of datafed-ws.cfg, from the
 * environment variables generate_ws_config.sh reads. Only variables that are
 * set (and non-empty) produce values.
 *
 * With scriptDefaults, unset variables take the defaults generate_datafed.sh
 * and generate_ws_config.sh gave them, as the container's former entrypoint
 * did. Use it when no config file is given, so that running without one
 * behaves like the old generated file.
 *
 * @param {object} env - Usually process.env.
 * @param {object} [options] - Optional settings.
 * @param {boolean} [options.scriptDefaults=false] - Apply the script defaults.
 * @returns {object} Sections server, oauth, core, operations.
 */
export function configFromEnv(env, { scriptDefaults = false } = {}) {
    const config = { server: {}, oauth: {}, core: {}, operations: {} };
    const set = (section, key, value) => {
        if (value !== undefined && value !== "") {
            config[section][key] = value;
        }
    };
    let domain = env.DATAFED_DOMAIN;
    let keyFile = env.DATAFED_WEB_KEY_PATH;
    let certFile = env.DATAFED_WEB_CERT_PATH;
    if (scriptDefaults) {
        const installPath = env.DATAFED_INSTALL_PATH || "/opt/datafed";
        domain = domain || "datafed.ornl.gov";
        keyFile = keyFile || `${installPath}/keys/${domain}.key`;
        certFile = certFile || `${installPath}/keys/${domain}.crt`;
    }
    set("server", "host", domain);
    set("server", "port", env.DATAFED_HTTPS_SERVER_PORT);
    set("server", "key_file", keyFile);
    set("server", "cert_file", certFile);
    set("server", "session_secret", env.DATAFED_ZEROMQ_SESSION_SECRET);
    set("server", "log-path", env.DATAFED_DEFAULT_LOG_PATH);
    if (domain) {
        // generate_ws_config.sh sets extern_url from the domain alone.
        set("server", "extern_url", "https://" + domain);
    }
    set("oauth", "client_id", env.DATAFED_GLOBUS_APP_ID);
    set("oauth", "client_secret", env.DATAFED_GLOBUS_APP_SECRET);
    if (env.DATAFED_CORE_ADDRESS_PORT_INTERNAL) {
        set("core", "server_address", "tcp://" + env.DATAFED_CORE_ADDRESS_PORT_INTERNAL);
    } else if (domain) {
        set("core", "server_address", "tcp://" + domain + ":7513");
    }
    if (env.DATAFED_GOOGLE_ANALYTICS_TAG !== undefined) {
        config.operations.google_analytics_tag = env.DATAFED_GOOGLE_ANALYTICS_TAG;
    } else if (scriptDefaults) {
        config.operations.google_analytics_tag = "";
    }
    return config;
}

/**
 * Merges a parsed config file over environment-derived settings: a value in
 * the file wins, the environment fills in what the file leaves unset.
 *
 * @param {object} fileConfig - Parsed datafed-ws.cfg, or {} when none is given.
 * @param {object} envConfig - Result of configFromEnv.
 * @returns {object} Merged configuration. Empty sections are omitted.
 */
export function mergeConfig(fileConfig, envConfig) {
    const merged = {};
    const sections = new Set([...Object.keys(envConfig), ...Object.keys(fileConfig)]);
    for (const section of sections) {
        const values = { ...(envConfig[section] || {}), ...(fileConfig[section] || {}) };
        if (Object.keys(values).length > 0) {
            merged[section] = values;
        }
    }
    return merged;
}

/**
 * Copies everything written to stdout and stderr into a log file as well, as
 * the former entrypoint did with tee. If the file cannot be opened the server
 * keeps logging to stdout/stderr only.
 *
 * @param {string} logDir - Directory for the log file; nothing is done if empty.
 * @param {string} fileName - Log file name.
 * @returns {string|null} The log file path, or null if not logging to a file.
 */
export function teeOutputToFile(logDir, fileName = "datafed-ws.log") {
    if (!logDir) {
        return null;
    }
    const logFile = path.join(logDir, fileName);
    let fd;
    try {
        fs.mkdirSync(logDir, { recursive: true });
        fd = fs.openSync(logFile, "a");
    } catch (e) {
        process.stderr.write(
            `WARNING: cannot write log file ${logFile} (${e.message}); logging to stdout only\n`,
        );
        return null;
    }
    for (const stream of [process.stdout, process.stderr]) {
        const write = stream.write.bind(stream);
        stream.write = (chunk, encoding, callback) => {
            try {
                fs.writeSync(fd, typeof chunk === "string" ? chunk : Buffer.from(chunk));
            } catch {
                // Keep serving if the log volume fills up or disappears.
            }
            return write(chunk, encoding, callback);
        };
    }
    return logFile;
}

/**
 * Path of the core server's public key, which the web server publishes at
 * /datafed-core-key.pub for repository servers.
 *
 * @param {object} env - Usually process.env.
 * @returns {string} The key path.
 */
export function coreKeyPath(env) {
    const credDir = env.DATAFED_CRED_DIR || "/opt/datafed/keys/";
    return path.resolve(credDir, "datafed-core-key.pub");
}
