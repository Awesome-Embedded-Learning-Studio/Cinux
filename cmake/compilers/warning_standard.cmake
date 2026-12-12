add_library(cinux_warnings INTERFACE)
target_compile_options(cinux_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Werror)
