# shellcheck shell=sh
# Sourced by the build scripts. run_in_container <image name> <Containerfile folder> <command…>
# builds the image and runs the command in it as the current user, with the repository at
# /src. Uses Docker or Podman; set CONTAINER=podman to choose.

run_in_container() {
    image=$1
    context=$2
    shift 2
    repository=$(cd "$(dirname "$context")/../.." && pwd)

    engine=${CONTAINER:-}
    for candidate in docker podman; do
        if [ -z "$engine" ] && command -v "$candidate" >/dev/null 2>&1; then
            engine=$candidate
        fi
    done
    if [ -z "$engine" ]; then
        echo "Docker or Podman is needed." >&2
        return 1
    fi

    "$engine" build --tag "$image" --file "$context/Containerfile" "$context" || return
    case $engine in
    podman) set -- --userns=keep-id "$image" "$@" ;;
    *) set -- --user "$(id -u):$(id -g)" "$image" "$@" ;;
    esac
    "$engine" run --rm --volume "$repository:/src" --workdir /src/desktop \
        --env HOME=/tmp --env B2OP_IN_CONTAINER=1 --env B2OP_WERROR "$@"
}
