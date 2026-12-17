# SAGE2 repository guidance

Read `SEED.md`, `docs/ROADMAP.md`, and `docs/BOOTSTRAP.md` before implementation.
SAGE2 is a new engine; `legacy/sage/` is a frozen upstream reference submodule,
never a default build dependency. Do not edit it to implement SAGE2.

Implement M0.1, M0.2, and M0.3 sequentially. Record actual test evidence before
promoting a gate. Bootstrap checks are not Milestone 0 engine verification.
Keep exceptions/RTTI restrictions private to engine targets, keep SQLite out of
the runtime, and keep both editor and managed consumers behind the C11 ABI.

Vendored sources are unmodified, pinned snapshots. Read `vendor/README.md`
before refreshing them; update provenance and hashes with every refresh.

Author local commits by default. Do not push code, branches, or tags to remote
repositories unless the user explicitly requests a push. The user handles
publication and remote repository visibility.
