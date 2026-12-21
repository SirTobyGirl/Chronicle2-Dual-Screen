# Crash collector

Takes the Thor build's crash reports (`ChronicleTwoCrashReport.java`), checks them, groups the same crash together and
lists them behind a password. One Python file, 3.11 or newer, nothing to install.

    CRASH_ADMIN_PASSWORD='at least 12 characters' python3 collector.py

- `http://127.0.0.1:18070` takes reports (`POST /v1/crash`) and answers `/health`. It lists nothing.
- `http://127.0.0.1:18071` is the list, read-only, with any user name and the password.

| Variable | Default | |
|---|---|---|
| `CRASH_ADMIN_PASSWORD` | none, required | the list's password |
| `CRASH_DATA` | `data` | where reports go; not a folder a web server serves |
| `CRASH_HOST`, `CRASH_PORT` | `127.0.0.1`, `18070` | the public side |
| `CRASH_ADMIN_HOST`, `CRASH_ADMIN_PORT` | `127.0.0.1`, `18071` | the list |
| `CRASH_KEEP_DAYS` | `90` | older reports are deleted; the app's prompt promises 90 |
| `CRASH_MAX_MB` | `2048` | all reports together; more are refused |
| `CRASH_PER_HOUR` | `12` | uploads per address |
| `CRASH_TRUST_PROXY` | off | `1` behind a reverse proxy: takes the address from the last `X-Forwarded-For` entry |

`python3 collector.py delete CODE ...` deletes reports, such as when a player asks. Addresses are counted in memory
for the rate limit and never written down.

## What it accepts

A zip of at most 4 MiB holding only these files, each within its unpacked size limit:

| File | Check |
|---|---|
| `meta.json` (required) | known fields only: build, device model, Android version, Android's exit reason |
| `report.txt` | the game's crash report header, kind and session |
| `darkchronicle.log` | text that starts like a session log |
| `config.json` | a JSON object |
| `autosave.json`, `save.json` | a save's fields and ranges, and the checksum the game wrote |

One of `report.txt` and an exit reason must be there. Everything else is refused. The checks cannot prove that a report
came from a real game, because the format and the checksum are public: treat every file as a stranger's. Load a player's save
only with `--save` pointing at a folder of its own.

## Putting it on a server

Run it as its own user, keep both listeners on `127.0.0.1` and let a web server add HTTPS. With Caddy, for example:

    reports.example.org {
        request_body {
            max_size 4MB
        }
        reverse_proxy 127.0.0.1:18070
    }

Set `CRASH_TRUST_PROXY=1` then. Reach the list through SSH rather than the internet:
`ssh -L 18071:127.0.0.1:18071 server`, then open `http://127.0.0.1:18071`.

`sudo ./install.sh --caddy reports.example.org` does all of this with `crash-collector.service`, a systemd unit. `Dockerfile` does the same in a container; publish its ports on the
host's loopback only: `docker run -d --restart unless-stopped --read-only -p 127.0.0.1:18070:18070 -p 127.0.0.1:18071:18071 -v crash-data:/data --env-file crash.env IMAGE`.

Then build the app with the address: `CHRONICLE_CRASH_URL=https://reports.example.org ./build-android.sh profile`.
Without it the app never offers to send anything.

Tests: `python3 -m unittest` in this folder.
