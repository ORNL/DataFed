#!/bin/bash

set -eu

Help() {
  echo "$(basename $0) Will check to make sure that there are currently"
  echo "               no other running pipelines before proceeding. This must"
  echo "               be used in conjunction with a job with a resource group."
  echo
  echo "Syntax: $(basename $0) [-h|a]"
  echo "options:"
  echo "-h, --help                        Print this help message"
  echo "-a, --gitlab-api-token            The GitLab API token for checking the"
  echo "                                  status of a pipeline."
}

GITLAB_DATAFED_REPO_API_TOKEN=$(printenv GITLAB_DATAFED_REPO_API_TOKEN || true)
if [ -z "$GITLAB_DATAFED_REPO_API_TOKEN" ]; then
  local_GITLAB_DATAFED_REPO_API_TOKEN=""
else
  local_GITLAB_DATAFED_REPO_API_TOKEN="$GITLAB_DATAFED_REPO_API_TOKEN"
fi

VALID_ARGS=$(getopt -o ha: --long 'help',gitlab-api-token: -- "$@")
if [[ $? -ne 0 ]]; then
  exit 2
fi
eval set -- "$VALID_ARGS"
while [ : ]; do
  case "$1" in
  -h | --help)
    Help
    exit 0
    ;;
  -a | --gitlab-api-token)
    local_GITLAB_DATAFED_REPO_API_TOKEN=$2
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

if [ -z "$local_GITLAB_DATAFED_REPO_API_TOKEN" ]; then
  echo "The GitLab token for accessing the API of the DataFed repo is missing."
  echo "It is a required parameter."
  exit 2
fi

# NOTE: Many of the functions below are taken from here: https://gitlab.com/alexandrchumakin/wait-pipeline/-/blob/main/wait-pipelines.sh?ref_type=heads
#
# Will call the GitLab API and print the response, which must be a JSON array.
#
# On an error GitLab returns a JSON object instead, e.g.
# {"error":"invalid_token","error_description":"..."}. That must not be passed
# on, because "jq length" would count its keys as if they were pipelines.
#
# The functions below run in command substitutions, where bash does not apply
# "set -e", so failures have to be returned explicitly.
#
# Example
#
# gitlab_api_get "pipelines?status=running"
gitlab_api_get() {
  local url="$CI_API_V4_URL/projects/$CI_PROJECT_ID/$1"
  local body_file http_status body
  body_file=$(mktemp) || return 1
  if ! http_status=$(curl --silent --show-error --retry 5 --noproxy '*' \
    --header "PRIVATE-TOKEN:$local_GITLAB_DATAFED_REPO_API_TOKEN" \
    --output "$body_file" --write-out '%{http_code}' "$url"); then
    rm -f "$body_file"
    echo "ERROR - Unable to reach the GitLab API at $url" >&2
    return 1
  fi
  body=$(cat "$body_file")
  rm -f "$body_file"

  if [ "$http_status" != "200" ]; then
    echo "ERROR - The GitLab API returned HTTP $http_status for $url" >&2
    case "$http_status" in
    401)
      echo "        GITLAB_DATAFED_REPO_API_TOKEN is invalid, expired or revoked." >&2
      echo "        Create a new token and update the CI/CD variable." >&2
      ;;
    403)
      echo "        GITLAB_DATAFED_REPO_API_TOKEN does not have sufficient permissions," >&2
      echo "        check its scope and role." >&2
      ;;
    404)
      echo "        The project was not found, or GITLAB_DATAFED_REPO_API_TOKEN does" >&2
      echo "        not have access to it." >&2
      ;;
    esac
    echo "        Response: $body" >&2
    return 1
  fi

  if ! echo "$body" | jq -e 'type == "array"' >/dev/null 2>&1; then
    echo "ERROR - Expected a JSON array from the GitLab API at $url" >&2
    echo "        Response: $body" >&2
    return 1
  fi
  echo "$body"
}

# Will grab all of the pipelines with the provided status
#
# Example
#
# get_pipelines "status"
get_pipelines() {
  gitlab_api_get "pipelines?status=$1"
}

# Will count all of the pipelines with the "running" status and the "pending" status
get_pipelines_count() {
  local pipelines active_count pending_jobs
  pipelines=$(get_pipelines running) || return 1
  active_count=$(echo "$pipelines" | jq '. | length')
  pending_jobs=$(get_pending_jobs_count) || return 1
  echo $((active_count + pending_jobs))
}

get_pending_jobs_count() {
  local pending_pipelines finished_jobs finished_jobs_len
  pending_pipelines=$(get_pipelines pending) || return 1

  jobs_count=0
  echo "$pending_pipelines" | jq '.[].id' | while read -r pipeline_id; do
    finished_jobs=$(gitlab_api_get "pipelines/$pipeline_id/jobs?scope[]=failed&scope[]=success") || exit 1
    finished_jobs_len=$(echo "$finished_jobs" | jq '. | length')
    if [ "$finished_jobs_len" -gt 0 ]; then ((jobs_count = jobs_count + 1)); fi
  done || return 1

  echo $jobs_count
}

start_time=$(date +%s)
pipelines_count=$(get_pipelines_count)

# Code execution will loop here until there is only one running pipeline... this one. At which point the job
# should proceed and thus release the resource group.
printf "Currently $pipelines_count active pipeline$([ $pipelines_count -gt 1 ] && echo "s were" || echo " was") found\n"
until [ $pipelines_count -eq 1 ]; do
  printf '.'
  pipelines_count=$(get_pipelines_count)
  sleep 5
done

end_time=$(date +%s)
total_time=$((end_time - start_time))
minutes=$((total_time / 60))
seconds=$((total_time - 60 * minutes))
final_time=$(echo "$([ $minutes -ne 0 ] && echo "$minutes minutes, " || echo "")$seconds seconds")
printf "\nLooks like it's only 1 active pipeline at this moment. Proceeding after $final_time\n"
