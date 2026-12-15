# NOTE this image must be built with respect to the base of the project i.e.
# cd ${PROJECT_ROOT} or cd DataFed
# docker build -f core/docker/Dockerfile .

ARG                        BUILD_BASE="debian:bookworm-slim"
ARG                      DEPENDENCIES="dependencies"
ARG                           RUNTIME="runtime"
ARG                       DATAFED_DIR="/datafed"
ARG              DATAFED_INSTALL_PATH="/opt/datafed"
ARG DATAFED_DEPENDENCIES_INSTALL_PATH="/opt/datafed/dependencies"
ARG                         BUILD_DIR="$DATAFED_DIR/source"
ARG         DATAFED_DEPENDENCIES_ROOT="$BUILD_DIR/external/DataFedDependencies"
ARG                         GCS_IMAGE="code.ornl.gov:4567/dlsw/datafed/gcs-ubuntu-focal"
ARG                           LIB_DIR="/usr/local/lib"
ARG                         CORE_BASE="gcr.io/distroless/cc-debian13:nonroot"

FROM ${DEPENDENCIES} AS core-build

SHELL ["/bin/bash", "-c"]

ARG DATAFED_DIR
ARG BUILD_DIR
ARG DATAFED_INSTALL_PATH
ARG DATAFED_DEPENDENCIES_INSTALL_PATH
ARG DATAFED_DEPENDENCIES_ROOT

ENV DATAFED_INSTALL_PATH="${DATAFED_INSTALL_PATH}"

# The intermediate build stage is used for running tests. Default to the
# test database so integration tests work out of the box without requiring
# callers to remember -e DATAFED_DATABASE_NAME=sdms_test.
ENV DATAFED_DATABASE_NAME="sdms_test"

# For communicating with repo server
EXPOSE 7512
# For listening to web server
EXPOSE 7513

RUN mkdir -p ${DATAFED_DEPENDENCIES_ROOT}/scripts/ && \
  mv ./scripts/dependency_versions.sh          ${DATAFED_DEPENDENCIES_ROOT}/scripts/ && \
  mv ./scripts/generate_dependencies_config.sh ${DATAFED_DEPENDENCIES_ROOT}/scripts/

COPY ./common                          ${BUILD_DIR}/common
COPY ./core/CMakeLists.txt             ${BUILD_DIR}/core/CMakeLists.txt
COPY ./CMakeLists.txt                  ${BUILD_DIR}
COPY ./scripts/generate_datafed.sh     ${BUILD_DIR}/scripts/
COPY ./scripts/generate_core_config.sh ${BUILD_DIR}/scripts/
COPY ./scripts/install_core.sh         ${BUILD_DIR}/scripts/
COPY ./cmake                           ${BUILD_DIR}/cmake
COPY ./core/server                     ${BUILD_DIR}/core/server

# ---------------------------------------------------------------------------
# Enable unit and integration tests so the intermediate image contains all
# test binaries. The production 'core' stage below still only copies the
# server binary, so tests never land in the production image.
# ---------------------------------------------------------------------------
RUN ${DATAFED_DEPENDENCIES_ROOT}/scripts/generate_dependencies_config.sh && \
    ${BUILD_DIR}/scripts/generate_datafed.sh && \
    ${DATAFED_DEPENDENCIES_INSTALL_PATH}/bin/cmake -S. -B build \
      -DBUILD_REPO_SERVER=False \
      -DBUILD_AUTHZ=False \
      -DBUILD_CORE_SERVER=True \
      -DBUILD_WEB_SERVER=False \
      -DBUILD_DOCS=False \
      -DBUILD_PYTHON_CLIENT=False \
      -DBUILD_FOXX=False \
      -DENABLE_UNIT_TESTS=True \
      -DENABLE_INTEGRATION_TESTS=False
RUN ${DATAFED_DEPENDENCIES_INSTALL_PATH}/bin/cmake --build build -j 8
RUN ${DATAFED_DEPENDENCIES_INSTALL_PATH}/bin/cmake --build build --target install

# Stage the production file tree: the server binary and the directories it
# writes to (keys, logs), owned by root's group so any UID run with group 0
# (compose runs core as "${DATAFED_UID}:0") can write them.
RUN mkdir -p /image-root/opt/datafed/core /image-root/opt/datafed/keys \
             /image-root/opt/datafed/logs && \
    cp ${DATAFED_INSTALL_PATH}/core/datafed-core /image-root/opt/datafed/core/ && \
    chmod 0775 /image-root/opt/datafed/keys /image-root/opt/datafed/logs

# ===========================================================================
# Production image: only the server binary, on a distroless base (glibc,
# libstdc++, CA certificates; no shell or package manager). The binary reads
# its settings from a --cfg file and/or the DATAFED_* environment variables,
# writes its own log file, and generates its keys on first start.
# ===========================================================================
FROM ${CORE_BASE} AS core

# Defaults the former entrypoint scripts used. Override any of them, or pass a
# config file with --cfg, at run time.
ENV DATAFED_CRED_DIR="/opt/datafed/keys/" \
    DATAFED_DEFAULT_LOG_PATH="/opt/datafed/logs" \
    DATAFED_DATABASE_IP_ADDRESS_PORT="http://127.0.0.1:8529" \
    DATAFED_DATABASE_NAME="sdms" \
    DATAFED_DATABASE_USER="root" \
    DATAFED_CORE_CLIENT_THREADS="2" \
    DATAFED_CORE_TASK_THREADS="2"

COPY --from=core-build --chown=0:0 /image-root/ /
COPY --from=core-build --chown=1000:0 /image-root/opt/datafed/keys /opt/datafed/keys
COPY --from=core-build --chown=1000:0 /image-root/opt/datafed/logs /opt/datafed/logs

# Fails the build if the binary cannot load on this base.
RUN ["/opt/datafed/core/datafed-core", "--version"]

# For communicating with repo server
EXPOSE 7512
# For listening to web server
EXPOSE 7513

# UID 1000 is the former image's "datafed" user, so files written to mounts
# keep the same owner when no --user is given. Group 0 owns the writable
# directories, so any UID run with group 0 (docker run --user "$(id -u):0")
# can use them.
USER 1000:0
WORKDIR /opt/datafed
ENTRYPOINT ["/opt/datafed/core/datafed-core", "--gen-keys-if-missing"]
