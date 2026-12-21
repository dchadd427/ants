// The network protocol number that the layout tests describe, in ONE place: a test that says "these are the layouts of protocol N" asserts that net::kProtocolVersion is this number, so a change of the protocol
// is a change of include/ants_net/protocol.hpp, web/front/lobby_net.js (PROTOCOL), this number and the golden bytes of the Hello (tests/data/lobby_messages.txt, which the encoder test prints again with
// ANTS_WRITE_LOBBY_MESSAGES=1), and no other line of a test. test_lockstep N2.1 holds the number itself to the protocol's history.
// kPinnedSimRules / kPinnedSimRulesMode187 pair this protocol with the active simulation rules: any bump of replay::kSimRules or replay::kSimRulesMode187 must also bump kProtocolVersion so older
// clients get RejectReason::VersionMismatch at the door instead of silent mid-match desyncs (test_replay RP7.9).
#pragma once

#include <cstdint>

namespace ants_test {
inline constexpr uint16_t kPinnedProtocol = 38;
inline constexpr uint16_t kPinnedSimRules = 28;
inline constexpr uint16_t kPinnedSimRulesMode187 = 29;
}  // namespace ants_test
