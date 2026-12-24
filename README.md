# cachesim

[![CI](https://github.com/Balram-Parmar/cachesim/actions/workflows/ci.yml/badge.svg)](https://github.com/Balram-Parmar/cachesim/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

A self-contained C++20 simulator for a two-level CPU cache hierarchy (L1 + L2 + main memory).
It supports direct-mapped, set-associative, and fully associative caches; LRU and FIFO
replacement; write-back and write-through policies; write-allocate and no-write-allocate
behaviour; hit/miss-rate and AMAT metrics; configuration comparisons; and reports in console
and Markdown formats.

No external libraries are required.

---

## Build

Requirements: a C++20 compiler (tested with GCC 16.2 and Clang 22) and CMake 3.16+
(Ninja or Make).

```sh
git clone https://github.com/Balram-Parmar/cachesim.git
cd cachesim
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

This produces:

- `build/cachesim` — the command-line simulator
- `build/cachesim_tests` — the unit test executable

Run the tests:

```sh
ctest --test-dir build --output-on-failure
# or directly:
./build/cachesim_tests
```

CMake options:

| Option | Default | Meaning |
| --- | --- | --- |
| `CACHESIM_BUILD_TESTS` | `ON` | Build `cachesim_tests` and register it with CTest |
| `CACHESIM_ENABLE_SANITIZERS` | `OFF` | Compile/link with `-fsanitize=address,undefined` (requires the ASan/UBSan runtime for your compiler) |
| `CACHESIM_WARNINGS_AS_ERRORS` | `OFF` | Treat compiler warnings as errors (`-Werror`, or `/WX` on MSVC) |

Warnings enabled on GCC/Clang: `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion`.
MSVC builds use `/W4 /permissive-`.

To install the CLI into a prefix:

```sh
cmake --install build --prefix "$HOME/.local"
```

---

## Quick start

```sh
# Single hierarchy on the built-in mixed workload (100,000 operations)
./build/cachesim run

# Compare all associativity options
./build/cachesim compare

# Full exploration suite: every preset combined, Markdown report to a file
./build/cachesim compare --preset all --count 200000 --format markdown --output report.md

# Replay the bundled trace on the bundled custom configurations
./build/cachesim compare --configs examples/compare.conf \
    --trace examples/traces/sample.trace

# Tweak one hierarchy from the command line and emit Markdown
./build/cachesim run --workload strided --count 50000 \
    --l1-size 16KB --l1-assoc direct --l1-policy FIFO -f markdown

# Use a single config file
./build/cachesim run --config examples/single.conf --count 20000
```

With no subcommand (`cachesim`) or with `help` / `--help` / `-h`, the usage text is printed.
`version` / `--version` prints the version.

---

## Command-line interface

```
cachesim run     [options]     simulate one L1 + L2 hierarchy
cachesim compare [options]     compare configurations on the same workload
```

Long options accept both `--option value` and `--option=value`. Short options `-f`, `-o`, and
`-h` accept the following argument (`-f markdown`, `-o report.md`). Options may appear in any
order after the subcommand.

### Workload options

If neither `--trace` nor `--workload` is given, the built-in `mixed` workload is used.

| Option | Default | Description |
| --- | --- | --- |
| `--trace FILE` | — | Replay a trace file instead of a synthetic workload |
| `--workload KIND` | `mixed` | `sequential`, `strided`, `random`, or `mixed` (aliases: `seq`, `stride`, `rand`, `mix`; case-insensitive) |
| `--count N` | `100000` | Number of synthetic operations (positive) |
| `--seed N` | `42` | Seed for the deterministic synthetic generator |
| `--write-ratio F` | `0.25` | Fraction of synthetic operations that are writes, `0..1` inclusive |
| `--working-set SIZE` | pattern-specific | Region size in bytes (see defaults below) |
| `--stride SIZE` | pattern-specific | Address step for `sequential` (default 8 B) or `strided` (default 256 B) |

Rules:

- Synthetic options (`--workload`, `--count`, `--seed`, `--write-ratio`, `--working-set`,
  `--stride`) cannot be combined with `--trace`.
- `--stride` is rejected by the `random` and `mixed` workloads.
- `sequential` and `strided` require `stride > 0` and `working-set >= stride`.
- `working-set` must be greater than zero and at most `2^64 - 8` bytes.

Sizes accept a positive integer followed by an optional unit:
`B`, `K`/`KB`/`KiB`, `M`/`MB`/`MiB`, `G`/`GB`/`GiB` (case-insensitive; **all units are
1024-based**). Units may be separated from the number by spaces (`32 KiB`). Fractions such as
`1.5MB` are not accepted.

### Cache configuration options

Command-line flags override values loaded from `--config`.

| L1 flag | L2 flag | Default (L1 / L2) | Description |
| --- | --- | --- | --- |
| `--l1-size SIZE` | `--l2-size SIZE` | 32 KiB / 256 KiB | Cache capacity |
| `--l1-block SIZE` | `--l2-block SIZE` | 64 B / 64 B | Block (line) size; L1 and L2 must match |
| `--l1-assoc SPEC` | `--l2-assoc SPEC` | 8 / 8 | `direct`, `full`, or a positive way count (`1` = direct) |
| `--l1-policy P` | `--l2-policy P` | LRU / LRU | `LRU` or `FIFO` |
| `--l1-write-policy P` | `--l2-write-policy P` | write-back / write-back | `write-back` or `write-through` (`wb` / `wt` accepted) |
| `--l1-write-allocate B` | `--l2-write-allocate B` | true / true | `true`/`false` (`yes`/`no`, `on`/`off`, `1`/`0` accepted) |
| `--l1-latency N` | `--l2-latency N` | 1 / 10 | Hit latency in cycles (positive) |
| — | — | memory 100 | `--memory-latency N` (alias `--mem-latency`) |

Long aliases also exist: `--l1-capacity`/`--l1-capacity-bytes` (and `l2` equivalents),
`--l1-block-size`, `--l1-associativity`, `--l1-replacement` (and `l2` equivalents).

Configuration validation:

- Capacity and block size must be positive; capacity must be an exact multiple of block size.
- In set-associative mode, `1 <= ways <= capacity / block_size`, and the number of lines must
  be divisible by the number of ways (equal set sizes).
- L1 and L2 block sizes must be equal.
- Latencies (`l1.latency`, `l2.latency`, `memory.latency`) must be positive.
- L1 is allowed to be larger than L2 (unusual, but geometrically valid).

### Configuration files

`--config FILE` loads one hierarchy. `--configs FILE` (compare only) loads an explicit list of
named hierarchies.

INI-style syntax:

```ini
# Top-level keys (outside any section) act as defaults. They may also be
# placed under an explicit [defaults] section.
l1.capacity = 32KB
l1.block_size = 64B
l1.associativity = 8
memory.latency = 100

[config "Direct-mapped L1"]
l1.associativity = direct

[config big-l2]
l2.capacity = 1MB
```

Parsing rules:

- Blank lines are ignored.
- `#` starts a comment anywhere on a line (the rest of the line is ignored).
- A line whose first non-space character is `;` is also a comment.
- Sections: `[defaults]` (same as top-level) and `[config NAME]`. `NAME` may be quoted with
  `"` or `'`, or unquoted; the keyword `config` is case-insensitive. Duplicate names are an
  error; unknown section names are an error.
- Every `[config NAME]` inherits the top-level/`[defaults]` values and overrides only the keys
  it lists.
- Lines have the form `key = value`; keys are case-insensitive. Duplicate keys: the last value
  wins.
- A UTF-8 BOM at the start of the file is accepted.
- The base defaults and every `[config]` section are validated when the file is loaded.
- A file used with `--config` may contain zero or one `[config NAME]` section. With one
  section, that section (plus defaults) is the effective configuration and its name is used in
  the report. With zero sections, the top-level/`[defaults]` keys form an unnamed configuration.
  A file with two or more sections is rejected for `--config`; use `--configs` to compare them.
- A file used with `--configs` must contain at least one `[config NAME]` section. Only those
  sections are compared (each shown with category `Custom`). `--configs` cannot be combined
  with `--preset`, `--config`, or any cache override flags.

Configuration keys:

| Key | Aliases | Values |
| --- | --- | --- |
| `l1.capacity`, `l2.capacity` | `.size` | Byte size (default L1 32 KiB, L2 256 KiB) |
| `l1.block_size`, `l2.block_size` | `.block` | Byte size (default 64 B for both) |
| `l1.associativity`, `l2.associativity` | `.assoc` | `direct`, `full`, or positive integer ways |
| `l1.replacement`, `l2.replacement` | `.policy` | `LRU` or `FIFO` |
| `l1.write_policy`, `l2.write_policy` | — | `write-back` or `write-through` |
| `l1.write_allocate`, `l2.write_allocate` | — | Boolean |
| `l1.latency`, `l2.latency` | `.hit_latency` | Positive integer cycles |
| `memory.latency` | `memory.hit_latency` | Positive integer cycles |

Effective precedence: built-in defaults → `--config` file (defaults, then its single
`[config]`) → command-line cache flags.

See `examples/compare.conf` and `examples/single.conf`.

### Comparison presets

`compare` without `--configs` builds a comparison suite around the resolved base
configuration (built-in defaults + `--config` + cache flags):

| Preset | Configurations generated | Category shown in report |
| --- | --- | --- |
| `associativity` (default) | L1 and L2 both set to: direct-mapped, 2-way, 4-way, 8-way, fully associative | `Associativity` |
| `replacement` | All four combinations of L1 × L2 LRU/FIFO | `Replacement` |
| `block-size` | Both levels with 16, 32, 64, 128, 256 B blocks | `Block size` |
| `l1-size` | L1 = 4, 8, 16, 32, 64, 128 KiB (skipping sizes larger than L2) | `L1 size` |
| `l2-size` | L2 = 64, 128, 256, 512, 1024, 2048 KiB (skipping sizes smaller than L1) | `L2 size` |
| `all` | Union of all five suites in the order above | All of the above |

Invalid geometry combinations are skipped, and duplicate effective configurations are removed
(two configs are duplicates when capacity, block size, ways/sets, replacement, write policy,
write-allocate, and all three latencies match). For the built-in defaults, `all` yields 22
configurations. If a preset produces no valid configurations, the command fails with an
explanation. The `Category` column appears in console and Markdown reports when `--preset all`
is used.

### Report options

| Option | Default | Description |
| --- | --- | --- |
| `-f`, `--format FORMAT` | `console` | `console` (alias: `text`) or `markdown` (alias: `md`) |
| `-o`, `--output FILE` | stdout | Write the report to `FILE`; stdout then receives a single `Wrote ...` line |

Report format names are case-insensitive. Output files are written in binary mode with
truncation; if the file cannot be opened or written, an error is reported and the exit code is
non-zero.

### Exit codes

| Code | Meaning |
| --- | --- |
| `0` | Success, or help/version output |
| `1` | Any data/configuration error: unreadable file, invalid trace line, invalid configuration value, invalid workload option, invalid report format/preset value, output write failure |
| `2` | Command-line usage error: unknown command or option, missing option value, option combination not allowed (`--preset`/`--configs` on `run`, `--configs` with `--preset`/`--config`/cache flags) |

---

## Trace file format

One operation per line; tokens are separated by whitespace and/or commas.

```text
# comment
// also a comment
R 0x1000              # read 1 byte (default size)
W 0x1040 8            # write 8 bytes
L 0x2000, 4           # "load" alias for read, 4 bytes
S 0x2000 2            # "store" alias for write, 2 bytes
0x3000                # bare address = read 1 byte
2048                  # decimal addresses are accepted
```

- Mnemonics (case-insensitive): `R`, `read`, `L`, `load` → read; `W`, `write`, `S`, `st`,
  `store` → write. A bare address means a read.
- Addresses are decimal or `0x`/`0X`-prefixed hexadecimal, 64-bit unsigned.
- Optional size: decimal positive integer, at most `2^32 - 1` bytes; default 1.
- Trailing `#` comments are stripped. Full lines starting with `#` or `//` are ignored.
- An access whose range would wrap past `2^64 - 1` is rejected.
- Errors include the source name and 1-based line number, e.g. `trace.txt:12: unknown operation 'Q'`.

Operations wider than one block (or unaligned operations crossing a block boundary) are split
into one request per touched block, in ascending block order; see "Statistics" below.

A small hand-written example lives in `examples/traces/sample.trace`.

---

## Synthetic workloads

All synthetic operations are 8-byte accesses. They are generated deterministically from
`--seed` with `std::mt19937_64`; the same options and seed always produce the same trace.

| Kind | Access pattern | Default working set | Default stride |
| --- | --- | --- | --- |
| `sequential` | Address `(i × stride) mod working_set`, cycling through the region | 64 KiB | 8 B |
| `strided` | Same formula with a larger default step, typically creating set conflicts | 1 MiB | 256 B |
| `random` | Uniformly random 8-byte-aligned address in `working_set`: `(rand % floor(working_set / 8)) × 8` | 4 MiB | — |
| `mixed` | 80% uniform 8-byte accesses inside a hot region of `min(64 KiB, working_set)`, 20% sequential stream stepping 8 B through `working_set` (wrapping) | 2 MiB | — |

Each operation is independently a write with probability `--write-ratio` (rounded to a
1-in-1,000,000,000 threshold), otherwise a read. Address generation for random/mixed
operations consumes additional RNG values, so changing options changes the whole stream.

---

## Cache hierarchy model

### Structure and addressing

- Each level is characterized by capacity, block size, associativity, replacement policy,
  write policy, write-allocate flag, and hit latency. Memory has a single access latency.
- L1 and L2 must share the same block size. Addresses are translated to block addresses as
  `address / block_size`; byte offsets inside a block are not otherwise modelled.
- `block → set = block mod num_sets`, `tag = block / num_sets`. Fully associative is a single
  set; direct-mapped has one way.
- An operation of `size` bytes at `address` is split into requests for blocks
  `first = address / block_size` through `last = (address + size - 1) / block_size`, processed
  in ascending order. Each block request is an independent read or write of that whole line.
- L1/L2 latency values affect only the AMAT calculation; they do not delay or reorder events.

### Replacement

- On a hit, LRU moves the line to most-recently-used; FIFO does not change order on hits.
- On an install, invalid ways are filled first. If all ways are valid, LRU evicts the
  least-recently-used line and FIFO evicts the earliest inserted line.
- A writeback arriving from L1 (`applyWriteback`) refreshes LRU recency, does not change FIFO
  insertion order, and is not counted as L2 demand traffic.

### Write and fill behaviour

| Event | Behaviour |
| --- | --- |
| L1 read hit | Counts an L1 hit; no L2 traffic. |
| L1 read miss | Sends a read demand to L2; after L2 completes, installs the line clean in L1. If the L1 victim was dirty, it is written back (see below). |
| L1 write hit, L1 write-back | Counts a write hit; marks the L1 line dirty; no L2 traffic. |
| L1 write hit, L1 write-through | Counts a write hit; forwards the write to L2 as a write demand. |
| L1 write miss, write-allocate + write-back | Fetches through L2 as a read demand, then installs a dirty line in L1. If the L1 victim was dirty, it is written back. |
| L1 write miss, write-allocate + write-through | Sends the write to L2 as a write demand, then installs a clean line in L1. If the L1 victim was dirty, it is written back. |
| L1 write miss, no-write-allocate | Does not allocate in L1; sends the write to L2 as a write demand. |
| L2 read miss | Fetches from memory (`memory_reads++`), installs the line clean in L2; a dirty L2 victim adds `memory_writes++`. |
| L2 write hit, L2 write-back | Marks the line dirty; no memory traffic. |
| L2 write hit, L2 write-through | Forwards the write to memory (`memory_writes++`). |
| L2 write miss, write-allocate + write-back | Fetches the block from memory (`memory_reads++`), installs it dirty; a dirty victim adds `memory_writes++`. |
| L2 write miss, write-allocate + write-through | Fetches the block (`memory_reads++`), installs it clean, and writes through to memory (`memory_writes++`); a dirty victim adds `memory_writes++`. |
| L2 write miss, no-write-allocate | Writes directly to memory (`memory_writes++`); no L2 allocation. |
| L1 dirty victim writeback | `l1_writebacks++`. If the block is present in L2 (`l1_writebacks_l2_hits++`, LRU refreshed): with write-back L2 it is absorbed and marked dirty (no memory write); with write-through L2 it is forwarded (`memory_writes++`). If absent from L2, it goes to memory (`memory_writes++`). |

Ordering details worth knowing:

- On an L1 miss, the L2 demand (fill) is processed **before** the L1 installs the new line and
  its dirty victim is written back. Consequently, if the L2 fill evicts the resident L2 copy of
  that L1 victim, the subsequent L1 writeback misses in L2 and is written straight to memory
  (one memory write for the L2 eviction if that copy was dirty, plus one for the writeback).
- Write-allocate write misses always fetch the full block from the next level first, even for a
  write covering an entire block. There is no special full-line-write optimisation.
- L2 is non-inclusive: L1 lines are not installed into L2 and L2 may evict blocks that are
  still present in L1.
- There are no coherence, prefetching, victim-cache, or MSHR/parallel-miss effects. Events are
  processed one operation and one block request at a time.

---

## Statistics and metrics

### What is counted

- `operations`: input operations (trace lines, or synthetic operations).
- `line_requests`: block-level requests generated after splitting multi-block operations. Each
  request is counted once in `l1.accesses` (and equals the sum of L1 hits + misses).
- L1 statistics (`accesses`, `reads`, `writes`, `hits`, `misses`, `read_hits`, `write_hits`,
  `evictions`, `dirty_evictions`) are per block request.
- L2 **demand** statistics count only demand requests forwarded from L1 (L1 misses and L1
  write-through writes). L1 writebacks are tracked separately (`l1_writebacks`,
  `l1_writebacks_l2_hits`) and do not increment `l2.accesses`, hits, or misses. A writeback
  that hits L2 marks the line dirty under write-back, but it is not a demand hit.
- `memory_reads`: every block fetch from main memory (L2 read misses and L2 write-allocate
  fetches).
- `memory_writes`: every write that reaches main memory: dirty L2 evictions, write-through
  writes, no-write-allocate bypass writes, and L1 writebacks that miss L2 or hit a
  write-through L2.
- An operation at an address whose range overflows 64 bits, or with size zero, is an error.

### Rates and formulas

All rates are in `[0, 1]` internally; console and Markdown reports render them as percentages.

```
L1 hit rate        = L1 hits / L1 accesses
L1 miss rate       = L1 misses / L1 accesses
L2 hit rate (local)  = L2 hits / L2 demand accesses
L2 miss rate (local) = L2 misses / L2 demand accesses
Global miss rate   = L2 misses / L1 accesses
L1 miss penalty    = L2 latency + L2 local miss rate × memory latency
AMAT               = L1 latency + L1 miss rate × (L2 latency + L2 local miss rate × memory latency)
```

- If L1 has zero accesses, L1 rates and AMAT are reported as 0. Console and Markdown reports
  display `n/a` for L2 local rates when L2 has no demand accesses.
- AMAT is the textbook sequential estimate: it starts from the L1 hit latency and adds the
  expected L2 and memory costs using local miss rates. Memory writes, replacement writebacks,
  and overlapping misses do not add extra stalls to AMAT, though they are counted in memory
  traffic and used as the ranking tie-breaker.
- `l2_global_miss_rate` expresses L2 misses relative to L1 requests rather than L2 requests.

### Comparison ranking

`compare` sorts configurations by:

1. Lowest `amat_cycles` (exact double comparison on the computed value),
2. Fewest memory transactions (`memory_reads + memory_writes`),
3. Configuration name, ascending lexicographic (byte) order.

The first row is reported as the best configuration. Ties are therefore broken deterministically
even when configurations are identical.

---

## Report formats

Both formats are available for both `run` (single configuration) and `compare`. Without `-o`,
the report is written to stdout. With `-o FILE`, the file is written and one status line is
printed to stdout: `Wrote <format> report to <path> (<N> bytes)`.

### Console (`console`, alias `text`)

Human-readable plain text with sections for workload, effective configuration, hit/miss rates,
estimated latency, traffic and replacement, and notes. Comparison reports use aligned tables
plus a best-AMAT summary line; `--preset all` adds a `Category` column.

### Markdown (`markdown`, alias `md`)

GitHub-flavoured Markdown with a workload summary, configuration table, and results tables.
Comparison reports include a ranking explanation; `--preset all` adds a `Category` column.
Names and details are escaped for table cells.

---

## Examples

- `examples/traces/sample.trace` — 55-operation hand-written trace exercising hot reads, write
  hits, an unaligned 8-byte write that crosses a block boundary, a stride-4 KiB conflict
  pattern, and a sequential streaming pass.
- `examples/compare.conf` — nine named configurations (baseline, associativities, L1 sizes,
  FIFO replacement, write-through L1, 128 B blocks, fast L2) sharing `[defaults]`.
- `examples/single.conf` — one 16 KiB / 4-way L1 + 512 KiB / 8-way L2 hierarchy.

```sh
# Custom comparison over the sample trace, Markdown
./build/cachesim compare --configs examples/compare.conf \
    --trace examples/traces/sample.trace -f markdown

# All presets, Markdown report
./build/cachesim compare --preset all --workload mixed --count 200000 \
    -f markdown -o report.md

# Single hierarchy from a file with CLI overrides
./build/cachesim run --config examples/single.conf --l2-latency 8 --count 50000
```

---

## Project layout

```text
CMakeLists.txt
LICENSE
README.md
.gitignore
.github/workflows/ci.yml
include/cachesim/
  cache.hpp        single-cache API, config, geometry, stats, eviction info
  hierarchy.hpp    two-level hierarchy config, stats, access API
  config.hpp       defaults, value parsers, INI loader, presets, config key
  metrics.hpp      Metrics struct and computeMetrics()
  trace.hpp        trace types and parser API
  workload.hpp     synthetic workload options, info, generator
  report.hpp       RunResult/CompareResult, simulation entry points, renderers
src/
  cache.cpp        geometry validation, lookup/install/writeback, LRU/FIFO
  hierarchy.cpp    protocol between L1, L2, and memory; traffic accounting
  config.cpp       size/bool/policy parsers, INI parser, validation, presets
  metrics.cpp      rates, miss penalty, AMAT
  trace.cpp        strict trace parser with line-numbered errors
  workload.cpp     deterministic synthetic workload generator
  report.cpp       console and Markdown renderers and output model
  report_util.hpp  shared formatting/escaping helpers
  main.cpp         CLI parsing, execution, exit codes
tests/
  test_main.cpp    self-contained test harness and unit tests
examples/
  compare.conf
  single.conf
  traces/sample.trace
```

---

## Testing

The test suite (`tests/test_main.cpp`, 1,146 assertions across 19 test groups) covers:

- geometry validation and deliverable invariants (direct, set-associative, fully associative,
  non-power-of-two geometry, error cases),
- direct-mapped, LRU vs FIFO, and set-associative replacement behaviour,
- dirty tracking and hit/miss counters,
- hierarchy protocol: write-back write-allocate, write-through, no-write-allocate at L1 and L2,
  writeback absorption, dirty L2 evictions, split accesses, overflow guards,
- metrics/AMAT including empty runs,
- trace parser and errors, workload determinism and bounds, config parsing and INI files,
  presets and deduplication, console and Markdown report formats, escaping, ranking, and
  report format parsing.

Run:

```sh
ctest --test-dir build --output-on-failure
```

For an assertion-heavy debug build of the standard library:

```sh
cmake -S . -B build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_CXX_FLAGS="-D_GLIBCXX_DEBUG -D_GLIBCXX_ASSERTIONS"
cmake --build build-debug && ./build-debug/cachesim_tests
```

Continuous integration runs on GitHub Actions (`.github/workflows/ci.yml`): GCC and Clang
builds in Release and Debug with warnings as errors, plus an ASan/UBSan test job.

---

## Assumptions and limitations

- Two cache levels (L1, L2) plus main memory; single-threaded, in-order, blocking execution.
- Only LRU and FIFO replacement policies; only write-back and write-through write policies;
  write-allocate is a boolean per level.
- L1 and L2 must share one block size. Cache capacities must be exact multiples of the block
  size, and set-associative caches must have equal-sized sets (total lines divisible by ways).
- L2 is non-inclusive and there is no coherence protocol, prefetching, or MSHR modelling.
- AMAT is an analytical estimate based on configured latencies; it does not include writeback or
  bus contention effects. Ranking uses AMAT first and memory transaction count second.
- Synthetic workloads always access 8 bytes at a time and choose reads/writes independently per
  operation; they are intended for controlled experiments, not as accurate application traces.
- Traces are loaded fully into memory; extremely large operation counts or cache capacities are
  bounded only by available memory and 64-bit address arithmetic.
- Report output is deterministic for a given executable/version, workload, and configuration.

---

## License

Released under the MIT License. See [LICENSE](LICENSE).
