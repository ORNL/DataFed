#!/bin/bash

set -euf -o pipefail

SCRIPT=$(realpath "$0")
SOURCE=$(dirname "$SCRIPT")
PROJECT_ROOT=$(realpath "${SOURCE}/../")

Help() {
  echo "$(basename $0) Build images for compose run by default will build all."
  echo
  echo "Syntax: $(basename $0) [-h|r|m|b|g]"
  echo "options:"
  echo "-h, --help                        Print this help message"
  echo "-r, --repo-images                 Build the repository images for "
  echo "                                  datafed."
  echo "-m, --metadata-images             Build the images for metadata services."
  echo "-b, --base-image                  Specify the base image to build off of"
  echo "                                  may be necessary if specific certs "
  echo "                                  are required. Applies to the"
  echo "                                  dependencies and runtime images."
  echo "-g, --gcs-base-image              Specify the Ubuntu 24.04 image to"
  echo "                                  build the GCS base image off of,"
  echo "                                  default ubuntu:24.04."
  echo
  echo "The runtime image (used by foxx) is built on debian:trixie-slim. When -b"
  echo "is given, its extra CA certificates (/usr/local/share/ca-certificates)"
  echo "are added to debian:trixie-slim and, without -g, to ubuntu:24.04, so"
  echo "e.g. -b datafed/base:latest from wsl-base-image covers every image."
}

VALID_ARGS=$(getopt -o hmrb:g: --long 'help',repo-images,metadata-images,base-image:,gcs-base-image: -- "$@")

BUILD_REPO="TRUE"
BUILD_METADATA="TRUE"
BASE_IMAGE=""
GCS_BASE_IMAGE="ubuntu:24.04"
RUNTIME_BASE_IMAGE="debian:trixie-slim"
GCS_BASE_IMAGE_SET="FALSE"
eval set -- "$VALID_ARGS"
while [ : ]; do
  case "$1" in
  -h | --help)
    Help
    exit 0
    ;;
  -r | --repo-images)
    BUILD_METADATA="FALSE"
    shift 1
    ;;
  -m | --metadata-images)
    BUILD_REPO="FALSE"
    shift 1
    ;;
  -b | --base-image)
    BASE_IMAGE="$2"
    shift 2
    ;;
  -g | --gcs-base-image)
    GCS_BASE_IMAGE="$2"
    GCS_BASE_IMAGE_SET="TRUE"
    shift 2
    ;;
  --)
    shift
    break
    ;;
  \?) # incorrect option
    echo "Error: Invalid option"
    exit
    ;;
  esac
done

# The dependencies image builds on the -b image (Debian 12), but the runtime
# image uses Debian 13 and GCS uses Ubuntu 24.04. When -b is given, derive
# local copies of those bases that trust the same extra CA certificates, so
# builds behind a TLS-intercepting proxy (e.g. with wsl-base-image's
# datafed/base) work for all of them. Debian and Ubuntu both keep those in
# /usr/local/share/ca-certificates.
derive_ca_image() {
  local target_image="$1" tag="$2" context
  context=$(mktemp -d)
  printf '%s\n' \
    'ARG CA_SOURCE_IMAGE' \
    'ARG TARGET_IMAGE' \
    'FROM ${CA_SOURCE_IMAGE} AS ca-source' \
    'FROM ${TARGET_IMAGE}' \
    'COPY --from=ca-source /usr/local/share/ca-certificates/ /usr/local/share/ca-certificates/' \
    'RUN apt-get update && \' \
    '    apt-get install -y --no-install-recommends ca-certificates && \' \
    '    update-ca-certificates && \' \
    '    rm -rf /var/lib/apt/lists/*' >"${context}/Dockerfile"
  docker build --build-arg "CA_SOURCE_IMAGE=${BASE_IMAGE}" \
    --build-arg "TARGET_IMAGE=${target_image}" \
    -t "$tag" "$context"
  rm -rf "$context"
}

if [[ -n "$BASE_IMAGE" ]]; then
  derive_ca_image "$RUNTIME_BASE_IMAGE" "datafed-local-base:trixie-slim"
  RUNTIME_BASE_IMAGE="datafed-local-base:trixie-slim"
  if [[ "$BUILD_REPO" == "TRUE" && "$GCS_BASE_IMAGE_SET" == "FALSE" ]]; then
    derive_ca_image "$GCS_BASE_IMAGE" "datafed-local-base:ubuntu-24.04"
    GCS_BASE_IMAGE="datafed-local-base:ubuntu-24.04"
  fi
fi

echo "BASE_IMAGE:     $BASE_IMAGE"
echo "GCS_BASE_IMAGE: $GCS_BASE_IMAGE"
echo "RUNTIME_BASE:   $RUNTIME_BASE_IMAGE"
echo "BUILD_METADATA: $BUILD_METADATA"
echo "BUILD_REPO:     $BUILD_REPO"

if [[ "$BUILD_METADATA" == "TRUE" ]]; then
  "${PROJECT_ROOT}"/external/DataFedDependencies/scripts/build_image.sh --base-image "$BASE_IMAGE"
  docker build \
    -f "${PROJECT_ROOT}/docker/Dockerfile.runtime" \
    "${PROJECT_ROOT}" \
    --build-arg "BASE_IMAGE=${RUNTIME_BASE_IMAGE}" \
    -t datafed-runtime:latest
  docker build -f \
    "${PROJECT_ROOT}/core/docker/Dockerfile" \
    --build-arg DEPENDENCIES="datafed-dependencies:latest" \
    --build-arg RUNTIME="datafed-runtime:latest" \
    --target core-build \
    "${PROJECT_ROOT}" \
    -t datafed-core-build:latest
  docker build -f \
    "${PROJECT_ROOT}/core/docker/Dockerfile" \
    --build-arg DEPENDENCIES="datafed-dependencies:latest" \
    --build-arg RUNTIME="datafed-runtime:latest" \
    "${PROJECT_ROOT}" \
    -t datafed-core:latest
  docker build -f \
    "${PROJECT_ROOT}/web/docker/Dockerfile" \
    --build-arg DEPENDENCIES="datafed-dependencies:latest" \
    --target ws-build \
    "${PROJECT_ROOT}" \
    -t datafed-web-build:latest
  docker build -f \
    "${PROJECT_ROOT}/web/docker/Dockerfile" \
    --build-arg DEPENDENCIES="datafed-dependencies:latest" \
    "${PROJECT_ROOT}" \
    -t datafed-web:latest
  docker build -f \
    "${PROJECT_ROOT}/docker/Dockerfile.foxx" \
    --build-arg DEPENDENCIES="datafed-dependencies:latest" \
    --build-arg RUNTIME="datafed-runtime" \
    "${PROJECT_ROOT}" \
    -t datafed-foxx:latest
fi

if [[ "$BUILD_REPO" == "TRUE" ]]; then
  source "${PROJECT_ROOT}/external/DataFedDependencies/scripts/dependency_versions.sh"
  cd "${PROJECT_ROOT}/external/globus-connect-server-deploy/docker"
  git checkout "$DATAFED_GCS_SUBMODULE_VERSION"
  # Parameterize the upstream Dockerfile so this stage honors --gcs-base-image.
  # Ubuntu 24.04 has far fewer CVEs reported against the packages GCS pulls in
  # (libsoup, libxml2, apache2, ...) than Debian. Pip in the venv needs an
  # explicit CA bundle to trust custom CAs.
  gcs_dockerfile="./docker-files/Dockerfile.ubuntu-24.04"
  if ! grep -q '^FROM ubuntu:24.04$' "$gcs_dockerfile"; then
    echo "ERROR - expected 'FROM ubuntu:24.04' in $gcs_dockerfile"
    exit 1
  fi
  awk '
    /^FROM ubuntu:24.04$/ {
      print "ARG BASE_IMAGE=ubuntu:24.04"
      print "FROM ${BASE_IMAGE}"
      print "ENV PIP_CERT=${PIP_CERT:-/etc/ssl/certs/ca-certificates.crt}"
      next
    }
    { print }
  ' "$gcs_dockerfile" |
    docker build --progress plain --tag "gcs-ubuntu-base:latest" \
      --build-arg "BASE_IMAGE=${GCS_BASE_IMAGE}" -
  cd "${PROJECT_ROOT}"
  "${PROJECT_ROOT}"/external/DataFedDependencies/scripts/build_image.sh --base-image "$BASE_IMAGE"
  docker build \
    -f "${PROJECT_ROOT}/docker/Dockerfile.runtime" \
    "${PROJECT_ROOT}" \
    --build-arg "BASE_IMAGE=${RUNTIME_BASE_IMAGE}" \
    -t datafed-runtime:latest
  docker build -f \
    "${PROJECT_ROOT}/repository/docker/Dockerfile" \
    --build-arg DEPENDENCIES="datafed-dependencies" \
    --build-arg RUNTIME="datafed-runtime" \
    "${PROJECT_ROOT}" \
    -t datafed-repo:latest
  docker build -f \
    "${PROJECT_ROOT}/repository/docker/Dockerfile.gcs" \
    --build-arg DEPENDENCIES="datafed-dependencies" \
    --build-arg RUNTIME="datafed-runtime" \
    --build-arg GCS_IMAGE="gcs-ubuntu-base" \
    "${PROJECT_ROOT}" \
    -t datafed-gcs:latest
fi
