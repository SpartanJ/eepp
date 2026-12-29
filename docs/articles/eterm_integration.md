# eterm shell integration

## Quake mode

Run `eterm --quake` to start the drop-down terminal. It starts visibly by default and introduces
the active global shortcut on the first successful registration. Enable **Launch Hidden** to start hidden on later
launches. Run the command again to show or raise the console, or to hide it when
it has keyboard focus. A desktop shortcut can run the same command even without a global
shortcut backend. In that case, Quake starts visibly and reports the unavailable backend in a
dialog once per profile. Later launches log the failure to standard error.

After the first-run introduction, eterm opens a dialog about a shortcut only when no Quake
shortcut works, or when a change you just made fails. While one shortcut still toggles the console,
problems with the other go to standard error and appear next to it in **Settings → General → Global Shortcuts**, for example
`(in use)`, `(invalid)`, or **Not assigned in desktop settings**.

Quake mode runs a single console across profiles. Launch options such as `--profile` and
`--quake-shortcut` apply when starting that console. Regular eterm windows can run alongside
it. The terminal, tabs, and running programs stay alive while the console is hidden.

Where the desktop supports built-in global shortcuts, **Mod+Shift+F11** toggles the console by
default. The local widget inspector uses **Mod+Alt+Shift+F11** to avoid intercepting it.
Mod is Command on macOS and Ctrl on Linux, BSD, and Windows. Saved shortcuts carry forward.
Set `--quake-shortcut=alt+f1` to override the primary shortcut for one launch. Both the primary and the optional secondary shortcut toggle the same
console. If neither shortcut works, eterm shows the console and reports the problem.

eterm always links the static Global Shortcuts module. Linux and BSD builds include its X11 and
Wayland backends, which load XCB and xkbcommon, or D-Bus, at runtime. macOS registers shortcuts on
the main application event loop through Carbon.
`Meta` is Command and `Alt` is Option in shortcut settings. macOS can reserve function keys
for hardware controls, so a letter shortcut such as `Meta+Ctrl+Shift+J` is useful for testing.

Both modes share the selected profile's `config.cfg`, keybindings, and color schemes. eterm uses
the same [profile and portable options](environment_variables.md#application-profile-directories)
in both modes. Quake mode keeps its own tab bar and session restore
preferences in `[quake]`. Its `state.cfg` and `session.json` are saved in the profile's `quake`
subdirectory.

These are the Quake defaults in `config.cfg`.

```ini
[quake]
shortcut = mod+shift+f11
secondary_shortcut =
width_percent = 100
height_percent = 90
horizontal_alignment = center
animation_ms = 160
launch_hidden = 0
hide_on_focus_loss = 0
tab_position = bottom
always_show_tab_bar = 1
show_tab_bar_when_split = 1
restore_last_session = 1
```

In a Quake window, use **Settings → Window → Quake Mode** to set width and height as percentages
of the display's usable area, choose left, center, or right alignment, and set slide duration in
milliseconds. Set the duration to `0` for an instant toggle. Turn on **Launch Hidden** to hide the
window on startup. Turn on **Hide on Focus Loss** to hide the window when you switch away. Set
the built-in shortcuts in **Settings → General → Global Shortcuts** when available. Clear the
secondary field to disable it. Changes apply to the running window. **Launch Hidden** controls the
next launch. On Wayland, eterm uses the desktop's shortcut settings to change existing assignments
when supported. Adding or removing the secondary shortcut can ask for desktop approval.
`--width`, `--height`, and `--quake-shortcut` set initial values for one launch.

On desktops that expose global pointer coordinates, Quake opens on the display under the pointer.
On Wayland, the compositor controls top-level window placement and focus. eterm shows the window
immediately at the compositor's chosen position. A launcher toggle can leave keyboard focus with
the previous application, in which case another toggle raises the console again.
The portal may ask the user to grant or change the shortcut. For an unpackaged host build, install
the supplied `eterm.desktop` in an XDG applications directory and make `eterm` available on `PATH`
so the portal can identify it as `eterm`.

### Haiku

In **Deskbar → Preferences → Shortcuts**, add a binding for the full path to eterm followed by
`--quake`. For **Ctrl+Shift+F11**, set **Shift** and **Control** to **Either**, select **F11** in
the **Key** column, and click **Save & apply** after entering the command. Haiku uses **Alt+F1**
for workspace switching. The shortcut starts Quake mode on the first press and toggles the
existing console on subsequent presses. If you use a launcher executable, have it start eterm
as a separate process so SDL can register eterm with the desktop.

## Shell behavior

eterm and ecode expose these options under **Settings → Terminal → Behavior**. They are enabled
by default and saved in the `[terminal]` section of each application's `config.cfg`:

```ini
[terminal]
inherit_working_directory = true
enable_osc8_hyperlinks = true
allow_osc52_clipboard_write = true
grapheme_clustering = true
detect_links = true
```

## Shell exit behavior

In eterm, **Settings → Terminal → Behavior → Close Terminal Tab on Exit** is enabled by
default for new profiles. When the shell exits, including through Ctrl+D at an empty prompt,
its tab closes. Closing the last tab exits eterm.

Disable the option to restart a successfully exited shell in the same tab. A nonzero exit code
keeps the exited terminal visible so its output can be inspected. This policy also applies to an
explicitly configured shell. The setting is saved as `close_on_exit` in `[terminal]`; existing
saved values are honored, and `--close-on-exit` enables closing for the launch.

In ecode, the corresponding setting is `close_terminal_tab_on_exit` and defaults to disabled.
It uses the same close-or-restart policy for terminal tabs; closing one does not exit the editor.
The status-bar terminal panel always keeps at least one tab, creating a replacement when its
last tab closes.

## Mouse wheel and trackpads

Wheel input retains fractional movement on both axes. When an application captures the mouse,
eterm accumulates fractional wheel ticks and sends whole ticks using the application's mouse
protocol. Larger deltas can produce multiple reports, including when several input events arrive
in one UI frame. A traditional wheel tick still produces one report. Applications that use
alternate-screen scrolling without mouse capture receive cursor keys instead. Extremely large
events are limited to 128 reports per axis; excess whole ticks are discarded and the fractional
remainder is retained.

Shift overrides mouse capture for local selection and main-screen history scrolling. The existing
Ctrl+wheel font-size shortcuts remain available.

## Hyperlinks (OSC 8)

Programs can attach a target URI to text without printing the address:

```sh
printf '\033]8;;https://example.com/\033\\Example\033]8;;\033\\\n'
```

Use the default modifier with **Click** to open a link (**Ctrl** on Linux/Windows, **Cmd** on macOS). Right-click it for **Open Hyperlink**
and **Copy Hyperlink Address**. Opening supports `http`, `https` and `mailto`; other schemes can
be copied. Plain clicks and Shift+drag retain terminal mouse reporting and text selection behavior.
The existing **Open Link** action for URI-looking selected text remains available.

Hold the default modifier over a supported link to see a hand cursor, a thicker underline
and its target address at the bottom left of the terminal pane. The preview updates when the
modifier changes even if the pointer stays still. Long addresses are truncated to fit the pane.
The preview uses a thin top/right border with a rounded top-right corner and open left/bottom edges.
The application controls whether it prints a label alone or includes the URL as visible text;
eterm does not remove text sent by a terminal program.

Hyperlinks are enabled by default. Turning off **Enable Hyperlinks (OSC 8)** disables actions on
existing links and ignores new OSC 8 sequences in every open terminal. Turning it back on makes
previously recorded links available again; text printed while disabled has no link metadata.

## Links and paths in text

eterm also finds URLs and file paths in plain output, without any escape sequence. Hold the default
modifier over one to underline it and preview its target, then click to open it; right-click it
for **Open Link** and **Copy Link Address**. An OSC 8 hyperlink on the same text takes precedence.

Matching uses Ghostty's default link pattern:

- URLs with a scheme: `http`, `https`, `mailto`, `ftp`, `file`, `ssh`, `git`, `tel`, `magnet`,
  `ipfs`, `ipns`, `gemini`, `gopher` and `news`;
- absolute and relative paths: `/tmp/file`, `./build`, `../notes.md`, `~/.config/eterm`,
  `$HOME/src`, and paths with a directory and an extension such as `src/main.cpp`;
- Windows drive paths with either separator: `C:/Users/me/notes.md`, `D:\src\main.cpp`.

Text soft-wrapped across rows is matched as one line. A link is only offered when all of it is in
view: one that continues past the bottom of the viewport, or longer than about a kilobyte, is not
opened truncated. Relative paths resolve against the shell's
reported directory (OSC 7), or else the directory the terminal started in, and `~/` and a leading
`$VAR/` expand. A path is a link only if the file or directory exists; a trailing `:line` or
`:line:column`, as printed by compilers and `grep -n`, is ignored when needed to find it. URLs and
files open with the system's default application. When that is `ecode`, it also receives the line and
column; other applications only receive the file. Terminals inside `ecode` open text files in its own
editor. A sentence period immediately after a path is
ignored if the full path does not exist; an existing filename ending in a period takes precedence.

Full-screen programs often break long lines themselves, which leaves no wrap to follow. A path broken
that way is also joined, ignoring the indentation of the next row, when the rest of the word would not
have fit on its row and the joined path exists. URLs are not joined, as nothing can confirm them.

Turn off **Detect Links and Paths** to disable this in every open terminal.

## Working directories (OSC 7)

New tabs and splits inherit their source terminal's reported local directory. On Unix systems,
eterm automatically enables directory reporting for interactive Bash, zsh and fish sessions,
including the initial directory and subsequent `cd` commands. Bash and zsh retain the user's
startup files and prompt hooks; modern Bash/zsh login sessions and custom `ZDOTDIR` locations
are supported. Apple's legacy `/bin/bash` 3.2 login invocation is left unchanged; use an
ordinary interactive session or a current Bash for automatic reporting there.
Explicit commands/scripts and unsupported custom startup flags retain their original invocation.
PowerShell (`pwsh` and Windows `powershell.exe`) also reports its initial directory and each
subsequent prompt's directory. Profiles and existing prompts are retained, and `-NoProfile`,
`-NoLogo`, `-NoExit` and PowerShell login options are supported. Explicit commands, scripts and
other startup options retain their original invocation. Reporting covers local filesystem
directories, excluding UNC shares and virtual providers such as `Env:`. Windows execution
policies are respected; automatic reporting requires permission to run the bundled script.
Set `ETERM_SHELL_INTEGRATION=0` before launching eterm to disable automatic integration.
Other shells or prompts must emit OSC 7 when their directory changes. A report looks like
`OSC 7 ; file://localhost/absolute/path ST`; URI-encode spaces and other special characters.
For Windows drives, use a URI such as `file://localhost/C:/Users/name`.

eterm accepts an empty host, `localhost`, or the local machine's hostname. Remote hosts, malformed
encoding, relative paths and embedded NUL are rejected. Before creating a child, eterm checks the
directory locally. Missing or inaccessible directories fall back to that terminal's launch directory,
then the configured launch default. This does not infer a remote SSH directory as a local path.

Without a session to restore, the initial terminals retain the configured or command-line launch
directory. Launching an executable or using an explicit execute-in-shell command retains its launch
behavior. Disable **Inherit Working Directory** to always use the configured launch default for new
tabs and splits.

## Restoring the last session

In eterm, **Settings → Terminal → Behavior → Restore Last Session** is enabled by default and saved
as `restore_last_session` in `[terminal]`. Closing the window remembers its tabs, splits, renamed
tabs and each terminal's working directory, and the next start reopens them with new shells. Running
programs and scrollback are not restored. A directory that no longer exists falls back to the
configured launch default.

Starting eterm with a directory, an executable, `--execute` or `--tabs` neither restores nor replaces
the saved session. A session is restored once, so further windows open as new ones; when several are
open, the last one closed is remembered. Closing the last tab ends the session, and the next start is
a new one.

In ecode, these options apply to editor terminals and the status-bar terminal panel. When no source
directory is available or inheritance is disabled, ecode uses its configured project, current-file,
home, or custom directory preference. Explicit build/run and context-menu launch directories take
priority over inheritance.

## Program resume (OSC 7577)

Open new panes with **Restore Last Session** enabled. Local programs can register
a restore command using the [Program Resume Protocol](https://www.superlogical.com/rex/docs/build/program-resume).
Both controls are under **Settings → Terminal → Behavior**.

- **Resume Trusted Programs** (`recover_trusted_programs`) defaults to on for non-root users on Unix
  and for non-elevated processes on Windows.
  The built-in rules accept `pi --session <UUID>`, `omp --resume <UUID>` (or `-r`),
  `claude --resume <UUID>` (or `-r`), `codex resume <UUID>` and `agy --conversation <UUID>`.
  On Unix, the Codex rule also accepts `codex resume <UUID> --no-daemon`. See the table below for
  the other native commands. The rules select executables from the application's `PATH` and
  match any absolute paths in reports against them. On Windows, the three-argument rules also
  handle standard npm `.cmd` launchers.
- **Allow Other Programs to Resume** (`recover_other_programs`) defaults to off and permits other
  executables and argument combinations, including Pi reports with additional flags. Registered
  commands run automatically when the terminal is restored. On Windows, general commands must
  resolve to an `.exe`.

Changes to these controls apply to new panes and to the commands accepted when saving or restoring
a session.

Close the window with the program running. On restore, eterm runs the program after shell startup
in fish, Bash, zsh, or PowerShell with shell integration enabled. An accepted native record takes
priority over the experimental Codex and Claude recovery below. Programs report again after
resuming to register for the next restart.

ecode offers both controls in the same settings category for new terminal tabs in a project.
Reopen that project to resume its saved programs, or enable ecode’s workspace session restoration
to reopen the last project on startup.

### Confirmed native implementations

| Harness | Availability | Trusted resume command |
| --- | --- | --- |
| Codex CLI | Verified in 0.180.0 | `codex resume <UUID>` and its Unix `--no-daemon` form |
| Pi | 1.7.0+ | `pi --session <UUID>`. [Pi terminal setup](https://github.com/earendil-works/pi/blob/v1.7.0/packages/coding-agent/docs/terminal-setup.md#program-resume) |
| Docker Agent | 1.168.0+ | `docker-agent run --resume-instance <32-hex ID>`, optionally with `--data-dir <absolute path>` before `run`. [Docker Agent session guide](https://github.com/docker/docker-agent/blob/main/docs/features/sessions/index.md#terminal-program-resume) |
| October | Implemented | `october --session <UUID>`, optionally with `--session-dir <absolute path>` before `--session`. [October terminal setup](https://github.com/october-dev/october-harness/blob/main/packages/coding-agent/docs/terminal-setup.md#program-resume) |
| DSH Pi TUI | Implemented | On Linux and macOS, the reported `/usr/bin/env DSH_HOME=<path> DSH_PI_TUI_BACKEND=<daemon or direct> <node> <dsh entry> --profile <name> --session <full ID>` form. [DSH Pi TUI terminal integration](https://github.com/XMoon/dsh-pi-tui/blob/main/README.en.md#terminal-integration) |

For DSH Pi TUI, the reported Node executable and DSH entry must resolve to `node` and `dsh` on
eterm’s `PATH`. The reported home must match `DSH_HOME` in eterm’s environment or the default
`~/.dsh` when that variable is unset. The full session ID starts with `session-` or `session_`.

### Codex recovery and remote control

Use **Resume Trusted Programs** for current Codex. Keep **Try to Recover Agent Sessions
(Experimental)** off in new panes for this workflow. Run `codex` with its default `CODEX_HOME`
and let it discover the managed daemon. This gives the TUI its native `/rc` menu and lets eterm
save eligible conversations through OSC 7577. If you use experimental recovery for another
agent, `command codex` bypasses the wrapper for a single launch. Trusted recovery requires the
reported native executable to match the one eterm finds on its `PATH`.

Codex reports only saved, eligible local chats. It suppresses OSC 7577 with unrestricted
filesystem permissions, including the `danger-full-access` sandbox mode, or when the chat's
effective write access covers the Codex executable or its containing directory. A Codex binary
under the project directory is also ineligible. This check happens inside Codex. **Allow Other
Programs to Resume** cannot recover a report Codex does not send. Explicit `--remote` endpoints,
a non-default `CODEX_HOME`, some launch overrides, and SSH or multiplexer sessions also prevent
reporting.

## Experimental Codex and Claude session recovery

Standalone eterm can try to reopen a local Codex or Claude conversation when restoring its window.
This compatibility option is off by default. It resumes a saved conversation and covers Codex
launches without a usable OSC 7577 report. Live tools, pending approvals, unsent input and process
memory are outside its scope.

Enable **Settings → Terminal → Behavior → Try to Recover Agent Sessions (Experimental)** and open
new panes. Alternatively set these options in `config.cfg` and restart eterm:

```ini
[terminal]
restore_last_session = true
recover_harness_sessions = true
```

Recovery uses eterm's native CLI; Python is not required. Shell adapters support local fish, Bash
and zsh on macOS/Linux/FreeBSD, and PowerShell 5.1/7 on Windows. Automatic shell integration must
be enabled. Shell profiles load before the resume attempt.

When disabled, new panes receive no recovery plugin, wrapper or relay. Changing the setting does
not update the environment or functions already installed in open panes: close and reopen those
panes. Enabling it does not change account settings. Ordinary working-directory shell integration
is independent of recovery.

### Claude

Claude capture is automatic in newly enabled panes, including restored panes. eterm supplies a
private, temporary plugin containing its SessionStart hook through `CLAUDE_CODE_PLUGIN_DIRS`.
There is no manual hook installation or `claude` wrapper. Existing aliases, launch flags, settings,
hooks and plugin directories are preserved. The plugin is removed with the pane.

This requires Claude Code 2.1.280 or later, which supports the
[session plugin environment variable](https://code.claude.com/docs/en/env-vars).
Claude's own hook/plugin restrictions still apply: disabling hooks or starting with `--bare` or
`--safe-mode` prevents automatic capture. A manually installed eterm hook from an older setup can
be removed from Claude's settings; it is no longer required. Capture stores metadata only, without
reading conversations or producing model-visible stdout.

### Standalone Codex hooks

Add this entry to the `hooks.SessionStart` array in Codex's `hooks.json` (normally
`~/.codex/hooks.json`), preserving existing entries:

```json
{
  "hooks": {
    "SessionStart": [
      {
        "hooks": [
          {
            "type": "command",
            "command": "if [ -n \"$ETERM_HARNESS_DIRECTORY\" ] && [ -n \"$ETERM_HARNESS_BINARY\" ]; then \"$ETERM_HARNESS_BINARY\" --harness-session hook codex; fi"
          }
        ]
      }
    ]
  }
}
```

Review and trust the hook through Codex's `/hooks` interface. No hook-trust or permission bypass
is added to restored commands.

On Windows, use a fixed native executable path in the hook command, for example:

```json
"command": "\"C:/path/to/eterm-session.exe\" --harness-session hook codex"
```

Use your actual executable path. The native helper returns silently outside a recovery-enabled
pane. Installed Codex hooks remain configured after disabling recovery, but do no recovery work
without its pane environment. eterm does not change PowerShell execution policies. Windows packages
include `eterm-session.exe`, the console helper
these commands run, beside `eterm.exe`. If it is missing, eterm logs a warning and new panes start
without recovery.

### Codex with or without its daemon

Plain `codex` in a newly enabled pane uses a private, bearer-token-protected loopback WebSocket
relay to the existing local Codex daemon. The native relay records the exact thread selected by
that pane from matched protocol responses. The normal TUI and daemon handle authentication,
configuration, tools and approvals. This mode needs no capture hook. If the default daemon is
absent, eterm asks Codex to start it; it never restarts a running daemon.

Each launch passes the shell's current directory explicitly, so changing directories before running
`codex` selects that workspace even when the daemon started elsewhere. Explicit `-C`/`--cd`
overrides are retained; relative overrides resolve against the launching shell's directory.

`codex --no-daemon` uses standalone operation and the trusted SessionStart hook. Recovery saves
and restores the mode. On Windows, daemon mode requires native `codex.exe` on PATH; npm-only shims without an accessible
native executable are not resolved automatically.

The adapter preserves existing `codex` aliases/functions. `command codex`, explicit remote
invocations, one-shot subcommands and unrecognized options bypass the relay and run unchanged.
An initial prompt is recognized when it contains a space, as in `codex "fix the build"`; for a
single-word prompt, write `codex -- word`. The relay was validated with Codex 0.180.0 and its
local control socket. Provider
configuration must exist on the daemon; client-only provider definitions may not be available.

If the default daemon socket is stale, eterm asks Codex to start the daemon once and reconnects.
A saved non-default daemon socket must be started by its owner before the pane can resume.

### Native remote control with the Codex relay

On Linux with Codex 0.180.0 and a running managed daemon, leave the relay-backed conversation
open and run `command codex --remote unix://` in another pane with the same `CODEX_HOME`. Open
`/rc` there to check status, enable or disable remote control, or add a device. If remote control
is already enabled, `command codex remote-control pair` generates a pairing code. The relay-backed
TUI cannot open the native control menu. The daemon CLI's remote-control enable and disable
commands can restart the server in 0.180.0, so use the native menu for changes during active work.

A relay-backed conversation appeared in the phone's chat list after its first completed turn.
Once the chat appeared, we verified live turns in both directions on Codex 0.180.0.

### Testing conversation recovery

Start a fresh harness in a newly enabled pane and begin a conversation before testing recovery.
Standalone Codex requires the hook above and registers a conversation on its first turn, not when
its interface opens. Enabling recovery does not register a conversation that was already open.

Close the eterm window while the conversation is open, then reopen it. eterm tries the saved
exact session ID using daemon-connected `codex resume`, standalone `codex resume --no-daemon`, or
`claude --resume`. Returning to the shell prompt clears the association. Switching conversations
inside Codex updates it; if eterm cannot confirm which conversation a switch selected, it saves none
rather than an older one. Closing the last tab still ends the saved window session.

Missing standalone Codex hooks and unrecognized launches produce ordinary shell restoration.
Missing transcripts, directories or executables leave the shell available with a short message.
The helper never selects “latest” or replays the original task. It retains reported `CODEX_HOME`/`CLAUDE_CONFIG_DIR`
overrides, but does not reconstruct other one-off profiles, flags or environment overrides. The
harness can still require its own authentication or trust prompts.

To diagnose missing capture on macOS/Linux, check `echo "$ETERM_HARNESS_DIRECTORY"` in the pane
before starting Claude. It should name an existing private directory. After Claude starts, inspect
that directory's `active.json` from another pane while Claude remains open. It should contain
`"harness":"claude"` and the selected session's ID. Returning to the original shell prompt clears
the file, so checking it after exiting Claude cannot confirm capture. If the file is missing,
verify the pane's `CLAUDE_CODE_PLUGIN_DIRS` includes its recovery directory, Claude is recent
enough, and hooks/plugins are enabled. Settings or shell startup files that replace that variable
must retain eterm's entry. Claude's `/plugin` interface can show errors loading
`eterm-session-recovery`.

Nested/background agents, SSH, containers, multiplexers, custom shell startup modes, Windows
cmd.exe shells and crash recovery are outside this prototype's supported scope. Haiku has no
claimed harness support. Recovery depends on each harness's persistence and version compatibility.

## Clipboard writes (OSC 52)

Terminal programs, including programs running over SSH, can write text to the local system clipboard
using OSC 52. Writes are allowed by default. Turn off
**Allow Programs to Write to Clipboard (OSC 52)** to deny them in existing and future terminals.

Every xterm selection target (`c`, `p`, `q`, `s`, `0`–`7`, any combination, or an empty selector)
writes the system clipboard, so for example Neovim's `"*` register works. eterm has no separate
primary selection. Unknown targets, invalid Base64, embedded NUL and writes exceeding 256 KiB of
decoded text are ignored. Clipboard reads are unsupported; a read query never returns local
clipboard content.

## Program status (OSC 7501 and OSC 9;4)

Programs can report what they are doing without eterm reading their output or guessing from
activity. eterm supports two independent protocols:

```sh
# OSC 7501 (revision 0.4): records with state, optional kind, progress, app, title and msg.
msg=$(printf '%s' 'Approve deployment?' | base64 | tr -d '\n')
printf '\033]7501;state=working:app=demo:progress=40\033\\'
printf '\033]7501;state=blocked:kind=permission:app=demo:msg=%s\033\\' "$msg"
printf '\033]7501;state=done:id=build/test\033\\'
printf '\033]7501;state=clear\033\\'

# OSC 9;4: a single progress value. 0 clears, 1 normal, 2 error, 3 indeterminate, 4 paused/warning.
printf '\033]9;4;1;75\a'
printf '\033]9;4;0\a'
```

`OSC 7501;?` is answered with `OSC 7501;?`, which means the default state and kind sets. Reports
over a limit of the protocol, with invalid base64, invalid UTF-8 or control characters in `msg` or
`title`, or with an invalid `id` are discarded whole. eterm accepts up to 4095 bytes when a report
ends in BEL, and up to 4096 when it ends in `ESC \\`. Other `OSC 9` sequences, such as desktop
notifications, are not supported.

Records and progress are never merged. A terminal's single indicator is chosen like this:

- If any record exists, one record is shown. `blocked` wins, then `error`, `working`, `done` and
  `idle`; the latest update decides between equal states.
- Otherwise OSC 9;4 progress is shown. After an OSC 7501 report, this needs a new OSC 9;4 report
  that arrives while no record exists: clearing the records doesn't bring back older progress.

| Event | OSC 7501 records | OSC 9;4 progress |
| --- | --- | --- |
| New prompt (OSC 133 `A`) or process exit | Keeps `done` and `error` only | Cleared |
| No new report for 15 seconds | Kept: they need no heartbeat | Cleared |
| Full reset (RIS) or restart | Cleared | Cleared |
| Soft reset (DECSTR) or screen switch | Kept | Kept |

With `close_on_exit`, a tab whose shell exits closes as usual, status included.

In eterm, the status replaces the tab's icon, a reported percentage draws a bar along the tab's
bottom edge, and the details appear in the tab's tooltip, without changing the title. A `done` or
`error` that arrives while its terminal isn't the focused one in the focused window also colors the
tab's title until you focus that terminal. Then `done` returns to the normal icon, and `error` keeps
its icon until the program clears it. Seeing a result changes only the tab: the program's record
stays, and nothing is sent to the program. `working` and `blocked` always show. `show_program_status` in `[terminal]` (**Show Program Status** in Settings →
Terminal) hides it, and doesn't change what programs can report or query.

Applications that embed the terminal get `TerminalDisplay::getProgramStatus()`, and
`EventType::PROGRAM_STATUS_CHANGE` on the UI thread. A snapshot is immutable, holds both protocols'
state, and offers `presentation` with the selection above. Its presented text has bidi overrides
and invisible formatting removed, but remains untrusted: never treat it as markup or a command.

### Optional alerts

Settings → Terminal → Program Status Alerts has independent **OS Notifications** and **Play Sound**
switches. Both are off by default. Alerts normally cover OSC 7501 blocked, done and error, and OSC
9;4 error and paused/warning. **Include Working and Idle** adds other reported state changes.
**Alert for Active Terminal** is another opt-in: normally only terminals you are not currently
using can alert. These controls work independently of **Show Program Status**.
**Test Notification** sends one OS notification even when automatic notifications are disabled,
so you can check delivery without waiting for a program status change. Its description shows
submission status, errors, or a busy message. If submission succeeds without a banner, check OS
notification permissions and Do Not Disturb; macOS attributes these requests to eterm. Launch the signed `.app` and allow notifications
when the first request prompts you. Standalone binaries report that the app bundle is required.

Repeated reports and percentage/text refreshes stay silent. A new completion can alert even when
its text matches the previous completion. Alerts are limited to one every two seconds across the
application, and changes suppressed by focus or rate limiting are not replayed later. Only the
current resolved status is considered; intermediate states coalesced by the worker may be omitted.

Sound can be `chime`, `bell` or `pulse` (built-in synthesized cues), or a local MP3, PCM WAV, Ogg/Vorbis
or FLAC file. **Browse…** opens the file picker. The selected filename appears in the dropdown,
with its full path below it. Volume and a preview button are available in Settings. Audio loading and notification
helpers run outside the UI thread. Desktop delivery uses
[`EE::System::Notification`](desktop_notifications.md). OS notification delivery depends on system permissions, Do Not
Disturb, and a supported desktop notification helper (Zenity, MateDialog, Qarma or KDialog on Linux/BSD); on macOS
these notifications are delivered through eterm's native notification center. System notification sounds follow OS preferences; the separate sound option controls eterm audio.

The corresponding `[terminal]` keys are `program_status_notifications`, `program_status_sounds`,
`program_status_alerts_when_active`, `program_status_alerts_all_states`, `program_status_sound`
(default `chime`) and `program_status_sound_volume` (default `50`).

## Grapheme clusters (mode 2027)

A character can be written as several codepoints: a letter followed by combining accents, an emoji
with a skin-tone modifier or variation selector, a family joined with zero-width joiners, or a
flag made of two regional indicators. eterm keeps such a grapheme cluster in one cell (two for wide
characters), so copying, searching and word selection return it whole.

Clusters are shaped with the terminal font and its fallback fonts, so accents, Indic conjuncts,
emoji with skin tones, emoji ZWJ sequences and flags are drawn the way the font combines them. When
the font would draw a cluster wider than its cells (for example an emoji ZWJ sequence it does not
know, which falls apart into separate emoji), eterm draws the cluster's first codepoint instead.

eterm segments text with the [UAX #29](https://www.unicode.org/reports/tr29/) rules
by default (DEC private mode 2027) and gives each cluster one width:

- a cluster that contains another codepoint with its own width is two cells wide, so emoji ZWJ
  sequences and flags take two cells;
- a variation selector 16 (U+FE0F) after an emoji makes it two cells wide, and a variation selector
  15 (U+FE0E) makes it one cell wide;
- a zero-width codepoint that does not continue the previous cluster is ignored.

Programs that measure text with `wcwidth()` count such clusters per codepoint, so a line editor can
misplace its cursor on a line that contains them. A program can turn the mode off with
`printf '\033[?2027l'` (and back on with `\033[?2027h`); a reset restores the configured mode. Turn
off **Grapheme Clustering** under **Settings → Terminal → Behavior** to start every terminal with
the mode off. eterm then keeps the widths `wcwidth()` computes: zero-width codepoints such as
combining marks join the previous character, every other codepoint takes its own cells, and emoji
variation selectors join only emoji pictographs.

Check support with DECRQM: `printf '\033[?2027$p'` is answered with `\033[?2027;1$y` while the
mode is on and `\033[?2027;2$y` while it is off. Clusters keep at most 32 codepoints; further
codepoints are dropped.

Protocol references: [OSC 8](https://gist.github.com/egmontkob/eb114294efbcd5adb1944c9f3cb5feda),
[OSC 7 shell integration](https://wezterm.org/shell-integration.html),
[Ghostty clipboard defaults](https://ghostty.org/docs/config/reference#clipboard-write) and
[mode 2027](https://github.com/contour-terminal/terminal-unicode-core).
