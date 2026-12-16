# NOTE this image must be built with respect to the base of the project i.e.
# cd ${PROJECT_ROOT} or cd DataFed
# docker build -f web/docker/Dockerfile .
ARG                        BUILD_BASE="debian:bookworm-slim"
ARG                      DEPENDENCIES="dependencies"
ARG                           WS_BASE="gcr.io/distroless/cc-debian13:nonroot"
ARG                       DATAFED_DIR="/datafed"
ARG              DATAFED_INSTALL_PATH="/opt/datafed"
ARG DATAFED_DEPENDENCIES_INSTALL_PATH="/opt/datafed/dependencies"
ARG                         GCS_IMAGE="code.ornl.gov:4567/dlsw/datafed/gcs-ubuntu-focal"
ARG                         BUILD_DIR="$DATAFED_DIR/source"
ARG                           LIB_DIR="/usr/local/lib"
ARG         DATAFED_DEPENDENCIES_ROOT="$BUILD_DIR/external/DataFedDependencies"

FROM ${DEPENDENCIES} AS ws-build

ARG DATAFED_DIR
ARG BUILD_DIR
ARG DATAFED_INSTALL_PATH
ARG DATAFED_DEPENDENCIES_ROOT
ARG DATAFED_DEPENDENCIES_INSTALL_PATH

ENV DATAFED_INSTALL_PATH="${DATAFED_INSTALL_PATH}"
# This port is needed to communicate with the DataFed core server
EXPOSE 7513
# For communication with the public
EXPOSE 443

RUN mkdir -p ${DATAFED_DEPENDENCIES_ROOT}/scripts && \
        mv ./scripts/utils.sh                        ${DATAFED_DEPENDENCIES_ROOT}/scripts/utils.sh && \
        mv ./scripts/dependency_install_functions.sh ${DATAFED_DEPENDENCIES_ROOT}/scripts/dependency_install_functions.sh && \
        mv ./scripts/dependency_versions.sh          ${DATAFED_DEPENDENCIES_ROOT}/scripts/dependency_versions.sh && \
        mv ./scripts/generate_dependencies_config.sh ${DATAFED_DEPENDENCIES_ROOT}/scripts/generate_dependencies_config.sh

COPY ./CMakeLists.txt                 ${BUILD_DIR}
COPY ./scripts/generate_datafed.sh    ${BUILD_DIR}/scripts/
COPY ./scripts/generate_ws_config.sh  ${BUILD_DIR}/scripts/
COPY ./scripts/install_ws.sh          ${BUILD_DIR}/scripts/
COPY ./scripts/generate_web_package.cjs ${BUILD_DIR}/scripts/
COPY ./scripts/export_dependency_version.sh ${BUILD_DIR}/scripts/
COPY ./cmake                          ${BUILD_DIR}/cmake
COPY ./common/proto3                  ${BUILD_DIR}/common/proto3
COPY ./web                            ${BUILD_DIR}/web
COPY ./external/DataFedDependencies/web/package.json ${DATAFED_DEPENDENCIES_ROOT}/web/package.json
COPY ./external/DataFedDependencies/web/zeromq-compat ${DATAFED_DEPENDENCIES_ROOT}/web/zeromq-compat

RUN ${DATAFED_DEPENDENCIES_ROOT}/scripts/generate_dependencies_config.sh && \
        ${BUILD_DIR}/scripts/generate_datafed.sh && \
        ${DATAFED_DEPENDENCIES_INSTALL_PATH}/bin/cmake -S. -B build \
          -DBUILD_REPO_SERVER=False    \
          -DBUILD_AUTHZ=False          \
          -DBUILD_CORE_SERVER=False    \
          -DBUILD_WEB_SERVER=True      \
          -DBUILD_DOCS=False           \
          -DBUILD_PYTHON_CLIENT=False  \
          -DBUILD_FOXX=False           \
          -DBUILD_COMMON=False         \
          -DENABLE_INTEGRATION_TESTS=False
RUN ${DATAFED_DEPENDENCIES_INSTALL_PATH}/bin/cmake --build build
RUN ${DATAFED_DEPENDENCIES_INSTALL_PATH}/bin/cmake --build build --target install
# Resolve the application manifest and security overrides rather than retaining
# a dependency image's older node_modules tree. Keep dev modules for ws-build's
# unit-test entrypoint; the ws-assemble stage prunes them.
RUN . "${DATAFED_DEPENDENCIES_ROOT}/scripts/dependency_versions.sh" && \
    export NVM_DIR="${DATAFED_DEPENDENCIES_INSTALL_PATH}/nvm" && \
    . "$NVM_DIR/nvm.sh" && nvm use "$DATAFED_NODE_VERSION" && \
    npm --prefix "${BUILD_DIR}/web" install --install-links

ENTRYPOINT ["/opt/datafed/dependencies/bin/cmake", "--build", "build", "--target", "test"]

# ---------------------------------------------------------------------------
# Assemble the production file tree. A separate stage so ws-build keeps the
# dev modules its unit-test entrypoint needs.
# ---------------------------------------------------------------------------
FROM ws-build AS ws-assemble

ARG BUILD_DIR
ARG DATAFED_INSTALL_PATH
ARG DATAFED_DEPENDENCIES_ROOT
ARG DATAFED_DEPENDENCIES_INSTALL_PATH

# Keep only Node itself and the production application modules: not npm's
# bundled dependency tree, the web unit tests, or the zeromq prebuilds for
# other platforms (macOS, Windows, arm64, musl). node_modules is copied with
# links resolved, since zeromq links to the local zeromq-compat package.
RUN . "${DATAFED_DEPENDENCIES_ROOT}/scripts/dependency_versions.sh" && \
    export NVM_DIR="${DATAFED_DEPENDENCIES_INSTALL_PATH}/nvm" && \
    . "$NVM_DIR/nvm.sh" && nvm use "$DATAFED_NODE_VERSION" && \
    npm --prefix "${BUILD_DIR}/web" prune --omit=dev --ignore-scripts && \
    root=/image-root && app="$root${DATAFED_INSTALL_PATH}/web" && \
    mkdir -p "$app" "$root/usr/local/bin" \
             "$root${DATAFED_INSTALL_PATH}/keys" "$root${DATAFED_INSTALL_PATH}/logs" && \
    cp "$(nvm which "$DATAFED_NODE_VERSION")" "$root/usr/local/bin/node" && \
    cd "${BUILD_DIR}/web" && \
    cp -a datafed-ws.js version.js package.json proto3 services static views "$app/" && \
    cp -RL node_modules "$app/" && \
    rm -rf "$app/node_modules/.bin" && \
    zmq_build="$app/node_modules/zeromq-native/build" && \
    if [ -d "$zmq_build" ]; then \
      find "$zmq_build" -mindepth 1 -maxdepth 1 -type d ! -name linux -exec rm -rf {} + && \
      find "$zmq_build/linux" -mindepth 1 -maxdepth 1 -type d ! -name x64 -exec rm -rf {} + && \
      find "$zmq_build/linux/x64" -depth -type d -name "musl-*" -exec rm -rf {} +; \
    fi && \
    chmod 0775 "$root${DATAFED_INSTALL_PATH}/keys" "$root${DATAFED_INSTALL_PATH}/logs"

# ===========================================================================
# Production image: Node and the web application, on a distroless base (glibc,
# libstdc++, CA certificates; no shell or package manager). datafed-ws reads
# its settings from an optional config file argument and/or the DATAFED_*
# environment variables, writes its own log file, and publishes the core
# server's public key from /opt/datafed/keys/datafed-core-key.pub, which must
# be mounted (or written there by the core server).
# ===========================================================================
FROM ${WS_BASE} AS ws

ARG DATAFED_INSTALL_PATH

ENV DATAFED_CRED_DIR="/opt/datafed/keys/" \
    DATAFED_DEFAULT_LOG_PATH="/opt/datafed/logs" \
    NODE_ENV="production"

COPY --from=ws-assemble --chown=0:0 /image-root/ /
COPY --from=ws-assemble --chown=1000:0 /image-root${DATAFED_INSTALL_PATH}/keys ${DATAFED_INSTALL_PATH}/keys
COPY --from=ws-assemble --chown=1000:0 /image-root${DATAFED_INSTALL_PATH}/logs ${DATAFED_INSTALL_PATH}/logs

# Fails the build if Node or the zeromq addon cannot load on this base.
WORKDIR ${DATAFED_INSTALL_PATH}/web
RUN ["/usr/local/bin/node", "--input-type=module", "-e", "await import('zeromq'); console.log('node', process.version, 'zeromq ok')"]

# This port is needed to communicate with the DataFed core server
EXPOSE 7513
# For communication with the public
EXPOSE 443

# UID 1000 is the former image's "datafed" user, so files written to mounts
# keep the same owner when no --user is given. Group 0 owns the writable
# directories, so any UID run with group 0 (docker run --user "$(id -u):0")
# can use them.
USER 1000:0
# The working directory must stay the app directory: protobuf definitions are
# loaded from ./proto3.
ENTRYPOINT ["/usr/local/bin/node", "/opt/datafed/web/datafed-ws.js"]
