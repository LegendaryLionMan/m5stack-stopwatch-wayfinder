# Wayfinder project instructions

- Run `python tools/project.py status`. Use the [stopwatch-project workflow](.agents/skills/stopwatch-project/SKILL.md) and read [the requirements](00.%20Requirements/REQUIREMENTS.md).
- Read [BLE_PROTOCOL.md](BLE_PROTOCOL.md) and [NEXT-CHAT.md](NEXT-CHAT.md) before changing the firmware, Android app, radio policy or protocol. The integrated Casio build is synced from tracked Wayfinder sources as described in [firmware integration](firmware/README.md).
- Run `python tools/project.py verify --native-only` for host/protocol work. Run the applicable watch and Android builds before code handoff. Record host, flashed watch, and paired-phone evidence separately in [Testing](03.%20Testing/TESTING.md).
- Keep phone credentials and local tools outside Git. Update the [quick-reference card](quick-reference.html) when wearer controls or connections change.
