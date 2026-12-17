import { expect } from "chai";
import { configFromEnv, coreKeyPath, mergeConfig } from "../services/startup.js";

describe("configFromEnv", function () {
    it("maps the variables generate_ws_config.sh reads", function () {
        const config = configFromEnv({
            DATAFED_DOMAIN: "datafed.example.org",
            DATAFED_HTTPS_SERVER_PORT: "8443",
            DATAFED_WEB_KEY_PATH: "/k/cert.key",
            DATAFED_WEB_CERT_PATH: "/k/cert.crt",
            DATAFED_ZEROMQ_SESSION_SECRET: "secret",
            DATAFED_DEFAULT_LOG_PATH: "/logs",
            DATAFED_GLOBUS_APP_ID: "id",
            DATAFED_GLOBUS_APP_SECRET: "app-secret",
            DATAFED_CORE_ADDRESS_PORT_INTERNAL: "datafed-core:7513",
            DATAFED_GOOGLE_ANALYTICS_TAG: "",
        });
        expect(config).to.deep.equal({
            server: {
                host: "datafed.example.org",
                port: "8443",
                key_file: "/k/cert.key",
                cert_file: "/k/cert.crt",
                session_secret: "secret",
                "log-path": "/logs",
                extern_url: "https://datafed.example.org",
            },
            oauth: { client_id: "id", client_secret: "app-secret" },
            core: { server_address: "tcp://datafed-core:7513" },
            operations: { google_analytics_tag: "" },
        });
    });

    it("defaults the core address to the domain on port 7513", function () {
        const config = configFromEnv({ DATAFED_DOMAIN: "d.example.org" });
        expect(config.core.server_address).to.equal("tcp://d.example.org:7513");
    });

    it("ignores unset and empty variables", function () {
        const config = configFromEnv({ DATAFED_GLOBUS_APP_ID: "" });
        expect(config).to.deep.equal({ server: {}, oauth: {}, core: {}, operations: {} });
    });
});

describe("configFromEnv with scriptDefaults", function () {
    it("uses the generate_datafed.sh defaults for unset variables", function () {
        const config = configFromEnv({}, { scriptDefaults: true });
        expect(config.server).to.deep.equal({
            host: "datafed.ornl.gov",
            key_file: "/opt/datafed/keys/datafed.ornl.gov.key",
            cert_file: "/opt/datafed/keys/datafed.ornl.gov.crt",
            extern_url: "https://datafed.ornl.gov",
        });
        expect(config.core.server_address).to.equal("tcp://datafed.ornl.gov:7513");
        expect(config.operations.google_analytics_tag).to.equal("");
    });

    it("names the certificate after the domain and install path", function () {
        const config = configFromEnv(
            { DATAFED_DOMAIN: "d.example.org", DATAFED_INSTALL_PATH: "/srv/datafed" },
            { scriptDefaults: true },
        );
        expect(config.server.cert_file).to.equal("/srv/datafed/keys/d.example.org.crt");
        expect(config.server.key_file).to.equal("/srv/datafed/keys/d.example.org.key");
    });

    it("keeps values that are set", function () {
        const config = configFromEnv(
            { DATAFED_WEB_CERT_PATH: "/k/cert.crt" },
            { scriptDefaults: true },
        );
        expect(config.server.cert_file).to.equal("/k/cert.crt");
    });
});

describe("mergeConfig", function () {
    it("prefers config file values and fills the rest from the environment", function () {
        const merged = mergeConfig(
            { server: { host: "file-host" }, extra: { key: "v" } },
            { server: { host: "env-host", port: "443" }, oauth: {}, core: { server_address: "a" } },
        );
        expect(merged).to.deep.equal({
            server: { host: "file-host", port: "443" },
            core: { server_address: "a" },
            extra: { key: "v" },
        });
    });
});

describe("coreKeyPath", function () {
    it("uses DATAFED_CRED_DIR, defaulting to /opt/datafed/keys", function () {
        expect(coreKeyPath({})).to.equal("/opt/datafed/keys/datafed-core-key.pub");
        expect(coreKeyPath({ DATAFED_CRED_DIR: "/creds" })).to.equal("/creds/datafed-core-key.pub");
    });
});
