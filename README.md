# Project Rio ASM/C

A repo for all of the gecko codes made by Project Rio. Utilizes [CGecko](https://github.com/LittleCoaks/CGecko) to maximize convenience and efficiency for modders.
**Must read the CGecko README/Wiki before beginning your mods!**

## Setup
1. Clone this repo with:

```bash
git clone --recurse-submodules https://github.com/ProjectRio/ProjectRio-ASM
```

2. Pull submodules if CGecko is not already present

```bash
git submodule update --init --recursive
```

3. Copy/Paste `config.template.json` from the CGecko folder to the ProjectRio-ASM root directory. Change filename to `config.json` and include your configurations.

4. Setup and learn [CGecko](https://github.com/LittleCoaks/CGecko)

## Decomp headers

The game headers under `Include/` (everything except `Include/Rio/`) are
generated from the [MSSB decomp](https://github.com/LittleCoaks/mssb-dtk) by
`SyncFromDecomp.py` and committed, so building a code needs no decomp checkout.
`Include/_decomp_version.txt` names the decomp commit they came from. Don't
edit them by hand: hand-written headers go in `Include/Rio/`.

**Updates happen on their own.** Every day the *Sync decomp headers* workflow
(`.github/workflows/sync-decomp.yml`) syncs from mssb-dtk `main` and opens or
updates one `decomp-sync` PR:

- If every code still builds, the PR merges itself once CI passes.
- If some don't, it stays a draft and lists them. Push fixes to the
  `decomp-sync` branch and mark it ready; the bot leaves a branch alone once a
  person has pushed to it.

**Renames are followed into the mods.** A decomp rename keeps the thing in the
same place: a global keeps its address, a struct field its offset, an enum
constant its value. After writing the new headers the sync finds every name a
mod uses that the new headers lack, looks up the same address, offset or value,
and rewrites the mod to the new name, adding an `#include` when the name now
lives in another header (`DecompRenames.py`). What it can't follow is a layout
change, like an array that became two-dimensional or a field that became a
struct; those are what the draft PR lists.

**To sync yourself,** say to use a symbol you just added to the decomp, with
mssb-dtk cloned next to this repo in the Rio workspace (`Rio/mssb-dtk`):

```bash
git -C ../mssb-dtk pull
python SyncFromDecomp.py
python CGecko/build_all.py
```

Commit the headers and the mod changes together. The sync refuses a decomp
checkout with uncommitted changes or commits that are not on `origin/main`, so
the headers always match a commit anyone can fetch. CI checks that `Include/`
matches a fresh sync of the recorded commit.

## Tips
- Check out existing codes here in the Gecko Codes folder to see how other mods are typically written
- Update the submodules every so often to make sure you're on the latest version of CGecko

## Code lists

A *code list* is a set of codes packaged as one drop-in `GYQE01.ini`. Each list
is a manifest in `codelists/` naming the folders -- or the individual files --
it covers:

| List | Covers | Ships |
| --- | --- | --- |
| `ranked` | `Gecko Codes/Ranked` | on |
| `all` | `Gecko Codes` (everything) | off -- a catalog to pick from |
| `rio-server` | the files named in the manifest | off -- what the Rio server offers players |

Everything cgecko can build under those folders goes in, so **adding a code to
`Gecko Codes/Ranked` puts it in the ranked download** with no list to update.

```json
{
    "name": "Ranked",
    "folders": ["Gecko Codes/Ranked"],
    "enabled": true,
    "exclude": ["Gecko Codes/Ranked/superseded.asm"]
}
```

A list that is a deliberate selection names `files` instead of (or as well as)
`folders`. `rio-server` works that way: a new code is offered to players only
once its path is added to `codelists/rio-server.json`, never just because it
landed in a folder. A path that no longer exists fails `--check`, so renaming a
code cannot silently drop it from the server.

```json
{
    "name": "Rio Server",
    "files": ["Gecko Codes/Match/Disable Replays.c", "Gecko Codes/Menu/No Captains.c"],
    "enabled": false
}
```

Besides `GYQE01.ini`, every list is written as `gecko_codes.json` (name, authors,
code lines and description per code, for a program to read) and
`gecko_codes.txt` (the plain `Name [Authors]` / code / description layout the
in-service list has always used).

`exclude` is for the few files that must stay out -- it exists because cgecko
keys an ini entry by name, so two sources with the same code name would silently
collapse into one. The builder fails the list when that happens and names both.

Build them with `BuildCodeList.py`, or double-click a launcher in
`Build Code Lists/`:

```bash
python BuildCodeList.py            # every list, into dist/<list>/GYQE01.ini
python BuildCodeList.py ranked     # just one
python BuildCodeList.py --check    # validate the manifests, build nothing
```

This never touches the ini in your `config.json` -- each list is built to its
own file via cgecko's `--ini`. After adding or renaming a manifest, run
`python BuildCodeList.py --write-scripts` to refresh the launchers.

CI (`.github/workflows/build.yml`) runs on every push and pull request: it
checks the committed decomp headers (see above), compiles every code under `Gecko Codes/` plus the RioModPack bundle, then builds
the lists and uploads two artifacts -- **all-codes** (every code) and
**rio-server-codes** (only the selection in `rio-server.json`). On `main` the
same files are republished as the rolling **codes-latest** release, so the
server has a stable URL that always matches `main`:

```
https://github.com/ProjectRio/ProjectRio-Modding/releases/download/codes-latest/rio-server.json
```

A packaged ini **replaces** Rio's user ini; it is never merged into one. Rio
applies every ini it reads rather than letting one override another, so a code
that ends up in the file twice overruns the gecko region and hangs the boot.

### Happy modding!
