#pragma once

// The commands that need no window: `rinse clip`, `rinse run`, `rinse ops`,
// `--help` and `--version`. Each exits 0 or 1, with errors on stderr, and
// takes --json for agents and scripts.
namespace Cli {

bool wants(int argc, char *argv[]);
int run(int argc, char *argv[]);

} // namespace Cli
