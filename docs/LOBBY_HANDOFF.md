# Lobby card handoff (#687)

The game server lists a launching room through loading. During begin_match it registers the match before switching to Running. Web and Electron already request /lobbies before /live. The two responses can still have different ages because the public lists are cached separately. The shard directory could also read /live before launch and /lobbies after launch, leaving both lists empty for a poll.

The directory now finishes each shard's lobby read before starting its live read. Other shards, stats and busy counts still run concurrently. If the two lists overlap, the live row wins for that shard and slot.

The shared renderer remembers numbered Starting cards. The first missing snapshot starts a five-second deadline, enough for two normal polls. Redraws cannot extend it. A timer releases the slot even if polling stalls. A waiting row replaces the hold immediately, and a waiting room that disappears leaves no hold. Switching servers resets the history. The grid and host picker use the same layout while the raw feeds stay unchanged.

The key combines shard and slot, falling back to a numbered room code. Private rows can omit the code and live rows can omit a usable match ID. Display positions are tracked separately because two shards can report the same number. Unnumbered rows and rooms never observed starting cannot be safely distinguished from ordinary departures.

Regression coverage in electron-client/tests/lobby_pool.test.js exercises missing polls, expiry, cancellation, collisions and the Web timer. tests/scripts/test_hub_shards.py forces a launch while the lobby read is pending.
