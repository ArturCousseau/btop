# btop fork

Fork of [aristocratos/btop](https://github.com/aristocratos/btop) with a different default layout, simplified boxes and a process list grouped by application.

## Install

```sh
curl -fsSL https://raw.githubusercontent.com/ArturCousseau/btop/main/install.sh | sh
```

- Installs the latest release to `~/.local`, without root. Run it again to update. For another location use `| PREFIX=/some/path sh`.
- Linux needs glibc 2.36 or newer (Debian 12, Ubuntu 24.04).
- macOS needs version 14 or newer and Apple Silicon.
- Other systems have to compile it: `make && sudo make install`.

## Differences

| Option in `btop.conf` | Default | Effect |
| --- | --- | --- |
| `mem_beside_cpu` | `true` | Mem box to the right of the cpu box, other boxes below. Requires 80 columns. |
| `clean_ui` | `true` | Simplified cpu, net and gpu boxes, less buttons in the proc box. |
| `cpu_show_graph` | `false` | Use the original cpu box, with the usage graph, even if `clean_ui` is on. |
| `proc_grouped` | `true` | One line per application with only name, cpu and memory. Has priority over `proc_tree`. |

- Set all of them to `false` for the original behavior.
- Changed defaults: `shown_boxes` and preset 0 are `cpu mem proc` (press `3` for net, `5` for gpu) and `show_disks` is `false`.
- Keys: `v` toggles the grouped view, `e` opens the tree from it. Hidden buttons keep their keys.
- The clean cpu box has no clock, `clock_format` is only used by the original one.

### Net and gpu strip

- Net and gpu are hidden by default. When shown they are placed in a strip between cpu/mem and proc, next to each other if there is space, otherwise on separate rows.
- Requires `mem_beside_cpu`, `clean_ui`, the cpu and mem boxes and 28 rows (more with several gpus). Otherwise the original boxes are used.
- The rows are 6 lines high, or 4 in terminals with less than 36 rows. Temperature and power are then on the same line as the gpu usage.
- The loopback interface is never chosen by default. Select it with `b`/`n` or set `net_iface`.
- `sync`, `auto` and `zero` are not shown, but the keys `y`, `a` and `z` still work.

### Grouped view

- Application names come from `.desktop` files on Linux and the `.app` bundle on macOS. Exceptions are in `find_app_name()`.
- Kernel threads are hidden, they are still listed in the other views.
- `Other` is the cpu usage that no listed process accounts for: kernel threads and processes that started and exited between two updates, for example during a build. Hidden while filtering or without the cpu box.
- Can only be sorted by name, memory and cpu (`cpu direct` or `cpu lazy`).
- Signals, nice, follow and details only affect the oldest process of the group, not the whole group.
- Memory is the sum of RSS, so shared pages are counted more than once.

## Code

Everything specific to the fork is in `src/btop_fork.cpp` and `src/btop_fork.hpp`. Upstream files only get short hooks, list them with `git grep -n "Fork::"`. Prefer putting new logic in the fork files.

## Updating from upstream

```sh
git remote add upstream https://github.com/aristocratos/btop.git   # once per machine
git fetch upstream
git merge upstream/main
make
```

If a new collector reads `Config::getB("proc_tree")`, replace it with `Fork::tree_view()`.

## New release

Push a tag with the btop version and a counter for the fork. `.github/workflows/release.yml` builds the archives and publishes the release.

```sh
git tag v1.4.8-fork.1
git push origin v1.4.8-fork.1
```
