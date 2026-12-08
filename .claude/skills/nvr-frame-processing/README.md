# nvr-frame-processing (Claude skill)

Shared Claude skill for the NVR event-driven frame processing project. When a teammate loads it, Claude follows the team's architecture standards and the mandatory C++ rules (SOLID, RAII, memory management, design patterns) on every implementation.

## Contents

```
nvr-frame-processing/
├── SKILL.md                              # entry point: mandatory rules + routing
└── references/
    ├── architecture.md                   # 4-stage pipeline, performance strategies, frameworks
    ├── hardware-and-deployment.md        # Intel N100 / Radxa ROCK 5B, Docker, Frigate, MQTT
    ├── cpp-standards.md                  # SOLID, RAII, memory management, design patterns, checklist
    └── misra-and-coding-standards.md     # MISRA C++:2023, Core Guidelines, deviations, tooling, checklist
```

## Using it in a project

Pick one:

1. **Project-local (simplest):** copy the `nvr-frame-processing` folder into the project at `.claude/skills/nvr-frame-processing/` and commit it. Claude Code loads it automatically for anyone who clones the project.
2. **Personal install:** copy the folder to `~/.claude/skills/nvr-frame-processing/`.
3. **Shared repo:** keep this folder as its own GitHub repo and clone or submodule it into each project's `.claude/skills/` directory. Update by pulling the latest version.

Skill locations and loading behavior can change between Claude versions, so check the current Claude Code documentation if the skill does not appear.

## Maintaining it

- Treat changes like code changes: open a PR and get a review.
- Keep `SKILL.md` short. Put detail in `references/`.
- Tag releases (for example `v1.0.0`) so teams can pin a version.
- Re-verify hardware availability, prices, and Frigate configuration keys periodically, since they change.
- Assign an owner who keeps it current.
