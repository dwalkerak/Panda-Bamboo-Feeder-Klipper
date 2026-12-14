#!/bin/sh
set -eu

if [ "$#" -lt 2 ]; then
    echo "Usage: pbf-action.sh <IPv4 address> <load|unload|move|free|follow|stop|stage|ready|recover|preload> [mm]" >&2
    exit 2
fi

action=$2
case "$action:$#" in
    load:2|unload:2|move:3|free:2|follow:2|stop:2|stage:2|ready:2|recover:2|preload:2) ;;
    *) echo "Invalid feeder action or argument count: $action" >&2; exit 2 ;;
esac

address=$(python3 - "$1" "$action" "${3-}" <<'PY'
import ipaddress
import sys

try:
    address = ipaddress.IPv4Address(sys.argv[1])
except ValueError:
    sys.exit("Invalid feeder IPv4 address")

if sys.argv[2] == "move":
    try:
        mm = float(sys.argv[3])
    except ValueError:
        sys.exit("MM must be a number")
    if not -10000 <= mm <= 10000 or mm == 0:
        sys.exit("MM must be nonzero and between -10000 and 10000")

print(address)
PY
)

if [ "$action" = move ]; then
    set -- --data-urlencode "mm=$3"
else
    set --
fi

if ! response=$(curl --fail --silent --max-time 3 \
    --data "cmd=$action" "$@" "http://$address/api/action"); then
    printf '%s\n' 'Unable to communicate with the Feeder.'
    exit 1
fi

exec python3 - "$response" "$action" <<'PY'
import json
import sys

message = "Unable to communicate with the Feeder."
try:
    response = json.loads(sys.argv[1])
except json.JSONDecodeError:
    print(message)
    sys.exit(1)

# The general Stop endpoint already returns an ok acknowledgment.
if sys.argv[2] == "stop" and isinstance(response, dict) and response.get("ok") is True:
    print("Feeder stopped.")
    sys.exit(0)

if (not isinstance(response, dict) or not isinstance(response.get("accepted"), bool)
        or not isinstance(response.get("reason"), str) or not response["reason"].strip()):
    print(message)
    sys.exit(1)

print(response["reason"])
sys.exit(0 if response["accepted"] else 1)
PY
