# test/ — PC replica harness (optional)

`main.py` replays the firmware's exact Discord flow from a PC: registers
the same slash commands (idempotent PUT), connects the gateway, and on any
slash command does the defer(type 5) + PATCH webhook `@original` sequence
with every HTTP status/body printed.

Why: when a bot command misbehaves, this proves in seconds whether the
Discord API semantics/token/permissions are fine — isolating device-side
faults (TLS, memory, timing) from account-side ones before reflashing.

Run (needs Python + `pip install websockets requests`):

```
python test/main.py
```

It reads the token from `include/secrets.h` and IDs from
`include/config.h` (same gitignored files the firmware uses) and NEVER
prints secrets. Unplug the ESP32 first: one gateway session per bot token
(or the two clients kick each other).
