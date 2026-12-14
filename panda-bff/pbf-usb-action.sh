#!/bin/sh
set -eu

feeder=$1
action=$2
shift 2

case "$action" in
    move)
        [ "$#" -eq 1 ] || { echo "PBF_MOVE requires a distance."; exit 2; }
        set -- --mm "$1"
        ;;
    load|unload|unload_hub|unload_runout|stop|free|grip|follow|stage|ready|standby|recover|preload)
        [ "$#" -eq 0 ] || { echo "Unexpected action argument."; exit 2; }
        ;;
    *)
        echo "Unknown Panda-BFF action."
        exit 2
        ;;
esac

app_dir="$HOME/panda-bff"
exec "$app_dir/.venv/bin/python" -m panda_bff.control \
    --socket "$app_dir/data/control.sock" --selected "$feeder" "$action" "$@"
