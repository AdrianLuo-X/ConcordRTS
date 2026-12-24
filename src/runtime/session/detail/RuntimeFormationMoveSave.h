#pragma once

#include <iosfwd>

namespace concord::runtime::session_detail {

struct RuntimeGameSessionState;

namespace formation_move_save {

void write(const RuntimeGameSessionState& state, std::ostream& out);

} // namespace formation_move_save
} // namespace concord::runtime::session_detail
