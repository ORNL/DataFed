# NOTE this image must be built with respect to the base of the project i.e.
# cd ${PROJECT_ROOT} or cd DataFed
# docker build -f repository/docker/Dockerfile .

ARG                        BUILD_BASE="debian:bookworm-slim"
ARG                      DEPENDENCIES="dependencies"
ARG                           RUNTIME="runtime"
ARG                       DATAFED_DIR="/datafed"
ARG              DATAFED_INSTALL_PATH="/opt/datafed"
ARG DATAFED_DEPENDENCIES_INSTALL_PATH="/opt/datafed/dependencies"
ARG                         GCS_IMAGE="code.ornl.gov:4567/dlsw/datafed/gcs-ubuntu-focal"
ARG                         BUILD_DIR="$DATAFED_DIR/source"
ARG                           LIB_DIR="/usr/local/lib"
ARG         DATAFED_DEPENDENCIES_ROOT="$BUILD_DIR/external/DataFedDependencies"
ARG                         REPO_BASE="gcr.io/distroless/cc-debian13:nonroot"

FROM ${DEPENDENCIES} AS repo-build

SHELL ["/bin/bash", "-c"]
ARG DATAFED_DIR
ARG BUILD_DIR
ARG DATAFED_INSTALL_PATH
ARG DATAFED_DEPENDENCIES_ROOT
ARG DATAFED_DEPENDENCIES_INSTALL_PATH

ENV DATAFED_INSTALL_PATH="$DATAFED_INSTALL_PATH"
# This port is needed to communicate with the DataFed core server
EXPOSE 7512
# Not quite sure what 9000 is doing that 7512 isn't, difference between egress

# and ingress?
EXPOSE 9000

RUN mkdir -p ${DATAFED_DEPENDENCIES_ROOT}/scripts/ && \
         mv ./scripts/dependency_versions.sh          ${DATAFED_DEPENDENCIES_ROOT}/scripts/ && \
         mv ./scripts/dependency_install_functions.sh ${DATAFED_DEPENDENCIES_ROOT}/scripts/ && \
         mv ./scripts/generate_dependencies_config.sh ${DATAFED_DEPENDENCIES_ROOT}/scripts/

COPY ./common                                  ${BUILD_DIR}/common
COPY ./repository/CMakeLists.txt               ${BUILD_DIR}/repository/CMakeLists.txt
COPY ./CMakeLists.txt                          ${BUILD_DIR}
COPY ./scripts/generate_datafed.sh             ${BUILD_DIR}/scripts/
COPY ./scripts/generate_repo_config.sh         ${BUILD_DIR}/scripts/
COPY ./scripts/install_repo.sh                 ${BUILD_DIR}/scripts/
COPY ./cmake                                   ${BUILD_DIR}/cmake
COPY ./repository/server                       ${BUILD_DIR}/repository/server

RUN ${DATAFED_DEPENDENCIES_ROOT}/scripts/generate_dependencies_config.sh && \
  ${BUILD_DIR}/scripts/generate_datafed.sh && \
  ${DATAFED_DEPENDENCIES_INSTALL_PATH}/bin/cmake -S. -B build \
  -DBUILD_REPO_SERVER=True    \
  -DBUILD_AUTHZ=False         \
  -DBUILD_CORE_SERVER=False   \
  -DBUILD_WEB_SERVER=False    \
  -DBUILD_DOCS=False          \
  -DBUILD_PYTHON_CLIENT=False \
  -DBUILD_FOXX=False          \
  -DENABLE_INTEGRATION_TESTS=False
RUN ${DATAFED_DEPENDENCIES_INSTALL_PATH}/bin/cmake --build build -j 8
RUN ${DATAFED_DEPENDENCIES_INSTALL_PATH}/bin/cmake --build build --target install

# Stage the production file tree: the server binary and the directories it
# writes to (keys, logs), owned by root's group so any UID run with group 0
# (compose runs repo as "${DATAFED_UID}:0") can write them.
RUN mkdir -p /image-root/opt/datafed/repo /image-root/opt/datafed/keys \
             /image-root/opt/datafed/logs && \
    cp ${DATAFED_INSTALL_PATH}/repo/datafed-repo /image-root/opt/datafed/repo/ && \
    chmod 0775 /image-root/opt/datafed/keys /image-root/opt/datafed/logs

# ===========================================================================
# Production image: only the server binary, on a distroless base (glibc,
# libstdc++, CA certificates; no shell or package manager). The binary reads
# its settings from a --cfg file and/or the DATAFED_* environment variables,
# writes its own log file and generates its keys on first start. The core
# server's public key must be mounted at
# /opt/datafed/keys/datafed-core-key.pub, and the GCS container creates the
# repository directories.
# ===========================================================================
FROM ${REPO_BASE} AS repo

# Defaults the former entrypoint scripts used. Override any of them, or pass a
# config file with --cfg, at run time.
ENV DATAFED_CRED_DIR="/opt/datafed/keys/" \
    DATAFED_DEFAULT_LOG_PATH="/opt/datafed/logs" \
    DATAFED_GCS_COLLECTION_BASE_PATH="/mnt/datafed" \
    DATAFED_REPO_THREADS="2"

COPY --from=repo-build --chown=0:0 /image-root/ /
COPY --from=repo-build --chown=1000:0 /image-root/opt/datafed/keys /opt/datafed/keys
COPY --from=repo-build --chown=1000:0 /image-root/opt/datafed/logs /opt/datafed/logs

# Fails the build if the binary cannot load on this base.
RUN ["/opt/datafed/repo/datafed-repo", "--version"]

# This port is needed to communicate with the DataFed core server
EXPOSE 9000

# UID 1000 is the former image's "datafed" user, so files written to mounts
# keep the same owner when no --user is given. Group 0 owns the writable
# directories, so any UID run with group 0 (docker run --user "$(id -u):0")
# can use them.
USER 1000:0
WORKDIR /opt/datafed
ENTRYPOINT ["/opt/datafed/repo/datafed-repo", "--gen-keys-if-missing"]
