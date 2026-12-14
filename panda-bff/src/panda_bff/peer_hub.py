import asyncio
import json
import time
from http.client import HTTPConnection, HTTPException
from ipaddress import IPv4Address

POLL_INTERVAL = 0.2
MAX_AGE = 2.0
BODY_LIMIT = 4096


def fetch_physical_hub(address: str) -> dict | None:
    connection = HTTPConnection(str(IPv4Address(address)), timeout=0.3)
    try:
        connection.request("GET", "/api/status")
        response = connection.getresponse()
        if response.status != 200:
            raise OSError(f"Peer hub returned HTTP {response.status}")
        body = response.read(BODY_LIMIT + 1)
        if len(body) > BODY_LIMIT:
            raise ValueError("Peer hub status too large")
        status = json.loads(body)
        if not isinstance(status, dict):
            raise ValueError("Invalid peer hub status")
        hub = status.get("hub")
        if status.get("hub_source") == "local" and isinstance(hub, dict):
            main, ext = hub.get("main"), hub.get("ext")
            if type(main) is bool and type(ext) is bool:
                return {"main": main, "ext": ext}
        return None
    finally:
        connection.close()


class PeerHub:
    """Poll a Wi-Fi hub independently from the recipient's serial worker."""

    def __init__(self):
        self._address = ""
        self._poller: asyncio.Task | None = None
        self._sample: dict | None = None
        self._sampled_at = 0.0

    def read(self, address: str) -> dict | None:
        if address != self._address:
            self.close()
            self._address = address
            self._sample = None
            if address:
                self._poller = asyncio.create_task(self._poll(address))
        if time.monotonic() - self._sampled_at < MAX_AGE:
            return self._sample
        return None

    def close(self) -> None:
        if self._poller is not None:
            self._poller.cancel()
            self._poller = None

    async def _poll(self, address: str) -> None:
        while True:
            sampled_at = time.monotonic()
            try:
                sample = await asyncio.to_thread(fetch_physical_hub, address)
            except (OSError, HTTPException, ValueError):
                pass  # Transient failures leave the last sample to expire.
            else:
                self._sample = sample
                self._sampled_at = sampled_at
            await asyncio.sleep(POLL_INTERVAL)
