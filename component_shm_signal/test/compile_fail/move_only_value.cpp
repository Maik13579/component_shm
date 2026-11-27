// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0
#include <memory>
#include "component_shm_signal/signal.hpp"

int main()
{
  component_shm_signal::Signal<std::unique_ptr<int>> signal;
}
