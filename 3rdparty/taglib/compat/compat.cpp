// SPDX-License-Identifier: GPL-3.0-or-later
// (477) Two functions the libstdc++ of an older Sailfish OS does not have; without them the program
// would not start there (see README.md).
#include <iostream>
#include <new>

namespace std {

void ios_base_library_init() {}

// Not abort(): the reader catches it (a damaged file with an absurd size)
void __throw_bad_array_new_length() { throw std::bad_alloc(); }

} // namespace std

// What an older libstdc++ expects from the program instead of ios_base_library_init()
static std::ios_base::Init streams;
