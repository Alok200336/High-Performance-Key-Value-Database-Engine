# Binary protocol v1
Every message starts with 16 bytes in network byte order:
offset 0: ASCII KVDB (4); 4: version 1 (1); 5: operation or status (1);
6: reserved zero (2); 8: key length (u32); 12: value length (u32).
Request payload is key bytes then value bytes. No NUL terminator. Keys 1..1024
bytes, values 0..65536 bytes. Response key length is zero, response body at most
1048576 bytes. Clients may pipeline; responses remain ordered per connection.

| Opcode | Command | Request |
|---|---|---|
|1|PUT|key,value|
|2|GET|key|
|3|DELETE|key|
|4|SCAN|start,end (inclusive bytewise range)|
|5|EXISTS|key|
|6|COUNT|empty|
|7|FLUSH|empty|
|8|PING|empty|
|9|INFO|empty|
|10|STATS|empty|
|11|SAVE|empty|
|12|REPLICATE|empty (reserved until replication protocol)|
Status: 0 OK, 1 NOT_FOUND, 2 BAD_REQUEST, 3 INTERNAL, 4 LIMIT, 5 UNSUPPORTED.
GET returns binary value; SCAN returns repeated [u32 keylen,u32 valuelen,key,value]
records (empty body for no matches). COUNT/EXISTS use ASCII decimal; PING PONG.
Successful PUT, DELETE and FLUSH have empty body. Errors may have text body.
Malformed frame headers/oversized lengths close connection, preventing stream
desynchronization. Semantic errors receive status 2. SAVE checkpoints the persistent store (unsupported in memory mode).
REPLICATE is explicitly unsupported until implemented. The protocol is unauthenticated; bind localhost.
