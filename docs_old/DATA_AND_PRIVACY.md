# Data, Privacy, and Face Recognition Governance

## Purpose

Face recognition in Sentinel AI must be limited to authorized employee workflows. It is not a general public identification feature.

## Allowed Use Cases

- Employee access-zone validation.
- Unknown-person alerting in restricted employee-only zones.
- Attendance or presence verification where legally permitted.
- Safety incident context when an enrolled employee is involved.

## Required Controls

- Written customer policy for face recognition usage.
- Consent or other valid legal basis before employee enrollment.
- RBAC-protected enrollment and search APIs.
- Audit logs for enrollment, removal, match access, and admin changes.
- Configurable retention for embeddings, frames, clips, and audit logs.
- Human review for low-confidence or enforcement-sensitive matches.
- Ability to remove employee embeddings when employment or consent status changes.

## Data Storage Rules

Preferred storage:

- Store embeddings, not raw enrollment images.
- Encrypt embeddings at rest where supported by the deployment database layer.
- Keep clip and frame evidence under configured retention.
- Keep audit logs append-only where possible.

## Match Decision Policy

Recommended default thresholds:

- High-confidence recognized employee: `>= 0.90`.
- Review required: `0.75` to `0.89`.
- Unknown person: `< 0.75`.

Final thresholds must be calibrated with customer-approved data and site conditions.

## Operator UX Rules

- Show match confidence.
- Mark low-confidence matches as review required.
- Do not hide uncertainty.
- Log every operator acknowledgement or identity review action.
