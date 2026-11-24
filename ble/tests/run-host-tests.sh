#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
test_bin=$(mktemp)
trap 'rm -f "$test_bin"' EXIT HUP INT TERM
cd "$root"

cxx=${CXX:-c++}
"$cxx" -std=c++11 -Wall -Wextra -Werror -pedantic \
  -Ible/tests/fakes -Ible/include -Iinclude \
  ble/tests/test_ble_manager.cpp ble/src/ble_manager.cpp -o "$test_bin"
"$test_bin"

"$cxx" -std=c++11 -Wall -Wextra -Werror -pedantic \
  -Ible/tests/fakes -Ible/include -Iinclude \
  ble/tests/test_timer.cpp ble/src/timer_manager.cpp -o "$test_bin"
"$test_bin"

"$cxx" -std=c++11 -Wall -Wextra -Werror -pedantic \
  -Ible/tests/fakes -Ible/include -Iinclude -Ilib/Modular7Segment/src \
  ble/tests/test_boot.cpp ble/src/command_handler.cpp \
  ble/src/display_controller.cpp ble/src/timer_manager.cpp \
  lib/Modular7Segment/src/Modular7Segment.cpp -o "$test_bin"
"$test_bin"

"$cxx" -std=c++11 -Wall -Wextra -Werror -pedantic \
  -Ible/tests/fakes -Ible/include -Iinclude \
  ble/tests/test_nvs.cpp ble/src/nvs_storage.cpp -o "$test_bin"
"$test_bin"

"$cxx" -std=c++11 -Wall -Wextra -Werror -pedantic \
  -DEXPECTED_LED_DATA_PIN=27 \
  -Ible/tests/fakes -Ible/include -Iinclude -Ilib/Modular7Segment/src \
  ble/tests/test_display.cpp ble/src/display_controller.cpp \
  ble/src/timer_manager.cpp lib/Modular7Segment/src/Modular7Segment.cpp \
  -o "$test_bin"
"$test_bin"

"$cxx" -std=c++11 -Wall -Wextra -Werror -pedantic \
  -DLED_DATA_PIN=4 -DEXPECTED_LED_DATA_PIN=4 \
  -Ible/tests/fakes -Ible/include -Iinclude -Ilib/Modular7Segment/src \
  ble/tests/test_display.cpp ble/src/display_controller.cpp \
  ble/src/timer_manager.cpp lib/Modular7Segment/src/Modular7Segment.cpp \
  -o "$test_bin"
"$test_bin"

"$cxx" -std=c++11 -Wall -Wextra -Werror -pedantic \
  -Ible/tests/fakes -Ible/include -Iinclude -Ilib/Modular7Segment/src \
  ble/tests/test_commands.cpp ble/src/command_handler.cpp \
  ble/src/display_controller.cpp ble/src/timer_manager.cpp \
  lib/Modular7Segment/src/Modular7Segment.cpp -o "$test_bin"
"$test_bin"
