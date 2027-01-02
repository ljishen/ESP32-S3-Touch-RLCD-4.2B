# Firmware work

Before choosing a design, check [the architecture](docs/ARCHITECTURE.md) and [the evidence for that change](REVIEW.md#evidence-a-change-needs). Weigh persistent memory, stack, wakeups and redraws against the benefit. Start with the smallest relevant host or simulator check. Hardware, timing and power claims need board evidence.

Follow the [commit workflow](.claude/skills/commit/SKILL.md) for checks, review, board verification and delivery. Read its approval rules before changing partitions or stored settings. Read [board verification](.claude/skills/verify-board/SKILL.md) when judging whether evidence supports a hardware claim. Follow it before operating a device. Push or release only on request.
