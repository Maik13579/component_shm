// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0
#include <string>
#include "component_shm_signal/signal.hpp"

int main()
{
  component_shm_signal::Signal<std::string &&> signal;
}
