# Storage engine roadmap
Phase 1 is volatile, sharded hash storage. See architecture.md for the proposed
LSM/WAL file publication, crash recovery, and compaction safety rules. Phase 2
must pass recovery tests before claiming persistence. No current disk guarantee.
