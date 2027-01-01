#ifndef MOTECH_TIMED_HEADER_HPP
#define MOTECH_TIMED_HEADER_HPP

namespace game {

/** A template of a header of the game, which is timed as its sources are. */
template <typename Number> [[gnu::noinline]] Number twice(Number value) {
    return value + value;
}

} // namespace game

#endif
