# Replication roadmap
See architecture.md. Phase 1 is single node and has no replication, consensus,
or failover. Phase 3 will first target explicit fixed-leader authority before
any automatic election. Heartbeat timeout alone is not an election protocol.
