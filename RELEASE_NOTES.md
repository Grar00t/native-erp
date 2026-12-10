8 EngineTests UNVERIFIED(external): docker daemon not running, Collabora CODE image not pulled (script uses --pull never)

## G11 Root Cause (investigated)

Collabora CODE container starts and serves /hosting/discovery, but WOPI fetch
times out (~25s per test, 7 tests = 3m29s). Container exits after failures.
Suspected: WOPI host URL uses 127.0.0.1 which resolves to the container itself,
not the host. Fix requires --add-host=host.docker.internal:host-gateway in
docserver.sh plus WOPI host URL using the host IP.

This is infrastructure, not code. Do not block release on it.
