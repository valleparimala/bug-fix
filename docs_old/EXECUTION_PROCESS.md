# Sentinel AI Execution Process

## Delivery Rhythm

- Sprint length: 2 weeks.
- Sprint planning: first half-day of each sprint.
- Daily standup: 15 minutes.
- Backlog refinement: twice per sprint.
- Demo: final day of sprint.
- Retrospective: final day of sprint after demo.

## Branch and Review Flow

- `main`: production-ready baseline.
- `develop`: integrated sprint work.
- `feature/<story-id>-short-name`: individual story work.
- Pull requests require at least one review.
- CI must pass before merge.
- Security-sensitive changes require DevOps/QA-Security review.

## Story Lifecycle

1. Backlog: story exists but may need detail.
2. Ready: requirement, acceptance criteria, owner, dependencies, and test plan are clear.
3. In Progress: actively being implemented.
4. Blocked: cannot proceed due to missing input, hardware, access, or dependency.
5. In Review: implementation complete and under review.
6. Done: merged, tested, documented, and demo-ready.

## Definition of Ready

A story is ready when it has:

- Requirement description.
- Technical approach.
- Story points.
- Owner.
- Dependencies.
- Acceptance criteria.
- Test expectation.
- Known blockers or none.

## Definition of Done

A story is done when:

- Code/config/docs are committed.
- Unit or integration tests are added where applicable.
- Smoke path passes locally or in CI.
- Logs and metrics are available for production services.
- Documentation is updated.
- Acceptance criteria are demonstrated.

## Release Gates

Sprint 1 gate:

- One source produces events through the full pipeline.

Sprint 2 gate:

- GPU inference works and real detections are published.

Sprint 3 gate:

- Multi-worker ingestion and authenticated APIs work.

Sprint 4 gate:

- Operator workflow works end to end.

Sprint 5 gate:

- Production readiness report, monitoring, security, and runbooks are complete.

## Execution Order

1. Stand up infrastructure.
2. Establish schemas and contracts.
3. Build single-source pipeline.
4. Replace mock inference with GPU inference.
5. Add situation logic, PPE, and face recognition contracts.
6. Scale ingestion.
7. Add API/auth/dashboard/alerts/archive.
8. Harden, load test, document, and hand off.
