# Lookout

Lookout is [Hermes HQ](https://github.com/mrcharlesiv/hermes-hq-app) rebuilt as a native [Omarchy](https://omarchy.org) app: chat with your Hermes agents and answer their approvals and questions, in a Wayland window or straight from an Omarchy notification.

It's built the way Omarchy's own apps are: one C++ and Qt Quick program, started from Omarchy's app template, following the Omarchy theme and language live. The goal is everything HQ does. [PARITY.md](PARITY.md) tracks where each HQ feature stands.

**Status: Phase 2 of 7.** The daily chat works: several gateways (password or Sign in with Nous), the stored history with Markdown, math and highlighted code, and an offline screen that keeps trying. Approvals, a bot's questions and its prompts for a password, key, login or code come up in the window, and as Omarchy notifications, from every saved gateway. Not ready for daily use yet.

## Build and test

On Omarchy (Arch), with the dependencies:

```bash
sudo pacman -S --needed base-devel cmake ninja qt6-base qt6-declarative qt6-websockets qt6-svg qt6-wayland qt6-multimedia qt6-multimedia-ffmpeg libsecret gnome-keyring python syntax-highlighting libdatachannel opus speexdsp openssl
bin/build
dbus-run-session -- tests/with-keyring bin/test
```

`tests/with-keyring` gives the tests a throwaway keyring, so they never touch yours. The tests run against Lookout's fake Hermes gateway in `tests/fixtures/gateways/`, never a real one.

## Use it

```bash
cmake --install build --prefix ~/.local
lookout add-gateway Home https://your-gateway.example USERNAME   # asks for the password, which goes to your keyring
lookout add-gateway Work https://work-gateway.example --nous    # or Sign in with Nous, in your browser
lookout sign-in Work                                            # sign in again when a session ends
lookout                                                         # the window
lookout --background                                            # no window; approvals come as notifications
lookout status
lookout doctor           # checks the install, keyring and gateway, with the diagnostics report
lookout approve 1        # or: lookout deny 1
lookout gateways         # with more than one saved: * marks the one in use
lookout use Work         # move to another; Ctrl+G or the name in the header does the same in the window
lookout remove-gateway Work                                     # also takes its password out of the keyring
```

Then `lookout setup` adds what lives in your home folder: SUPER + SHIFT + L to open Lookout (in `~/.config/hypr/bindings.lua`, unless that key is taken), the bar widget on Omarchy's bar, and the `lookout.service` user unit that keeps `lookout --background` running from login; once you run Bots on this computer, the `lookout-host.service` unit too, so their scheduled jobs run with Lookout closed. It shows each change and asks before making it; `lookout teardown` takes each one back and leaves your gateways alone. [docs/local-checks.md](docs/local-checks.md) walks through the checks that need a real Omarchy desktop.

### As an Arch package

`packaging/arch/PKGBUILD` is the AUR package. Until it's published there, build it from a checkout:

```bash
cd packaging/arch
git -C ../.. archive --prefix=lookout-0.1.0/ -o "$PWD/lookout-0.1.0.tar.gz" HEAD
makepkg -si
lookout setup
```

CI builds the same package on every push, checks it with `namcap`, installs it and removes it again.

## Where things live

- Gateways: `~/.config/lookout/gateways.json` (name, address and username only, mode 0600).
- Transcripts: `~/.local/share/lookout/transcripts/<gateway>.json` (the newest 40 messages of the chat, mode 0600, so it paints before the gateway answers).
- Passwords, Nous sign-ins, and the password and API keys of Bots on this computer: your keyring, through the Secret Service (gnome-keyring on Omarchy). Never on disk. A Nous sign-in is kept as its access and refresh tokens, renewed as they near their end.
- Bar state: `$XDG_RUNTIME_DIR/lookout/bar.json`, mode 0600, the counts the bar widget shows, gone when Lookout stops.
- Control socket: `$XDG_RUNTIME_DIR/lookout/control.sock`, mode 0600. It's how the command line and the notification buttons reach the running app. Lookout opens no network port.

## License

GPL v3 or later (see [LICENSE](LICENSE)). [NOTICE](NOTICE) credits the fake gateway copied from Hermes HQ (GPL v3) and the starter files from Omarchy's app template (MIT). Lookout is not affiliated with Hermes HQ, Nous Research or Omarchy.
