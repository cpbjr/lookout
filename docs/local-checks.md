# Checks to run on Omarchy

CI builds Lookout and runs its tests on Arch Linux, but some of the Omarchy acceptance checks need a real Hyprland desktop: the window, the keyboard and clipboard, and notifications. These steps run them on your own machine against Lookout's fake gateway, so nothing touches a real Hermes gateway until you choose to add one.

Phase 0 should pass O1 and O2, plus a first pass of O3 and O4. Each step says what you should see.

## 1. Build and install

```bash
sudo pacman -S --needed base-devel cmake qt6-base qt6-declarative qt6-websockets qt6-svg qt6-wayland libsecret gnome-keyring python
git clone https://github.com/cpbjr/lookout.git
cd lookout
bin/build
dbus-run-session -- tests/with-keyring bin/test
cmake --install build --prefix ~/.local
```

You should see `100% tests passed`. `tests/with-keyring` gives the tests a throwaway keyring, so they don't touch yours. If `lookout` isn't found later, use `~/.local/bin/lookout`.

## 2. Start the fake gateway

In a terminal you leave open:

```bash
python3 tests/fixtures/gateways/chat-gateway.py --port 9400 --credentials /tmp/lookout-fixture.json
```

It makes up a username and password and writes them to that file. In a second terminal:

```bash
cat /tmp/lookout-fixture.json
lookout add-gateway Fixture http://127.0.0.1:9400 USERNAME-FROM-THE-FILE
```

Paste the password from the file when it asks. You should see "Saved Fixture. The password is in your keyring, not on disk."

## 3. Keep it running in the background

```bash
mkdir -p ~/.config/systemd/user
cp build/lookout.service ~/.config/systemd/user/
systemctl --user daemon-reload
systemctl --user enable --now lookout
systemctl --user status lookout
lookout status
```

You should see the service `active (running)` and `Fixture: connected`. If the service fails with a message about the display, tell me what `journalctl --user -u lookout -n 20` says: it means the service starts before Hyprland's session, and the unit needs a change.

## O1: native window

Open Lookout from the launcher (Super+Space, type Lookout), then:

```bash
hyprctl clients | grep -B2 -A20 'class: lookout'
```

You should see `xwayland: 0`, and the window should appear the moment you press Enter in the launcher. Running `lookout` again from a terminal should bring the same window forward, not open a second one.

## O2: typing and the clipboard

- Type "hello" in the message box and press Enter. The fake gateway's reply streams in.
- Select some of the reply with the mouse, copy it, and paste it into another app.
- Copy text from another app and paste it into the message box.
- Ctrl+/ shows the shortcuts, Ctrl+L goes to the message box, Ctrl+W closes the window. Omarchy's own shortcuts (Super+W, moving between workspaces) should work as for any window.

## O3: approvals from a notification (first pass)

1. Type "please approve" and press Enter. A card shows in the window, and an Omarchy notification asks to run `rm -rf build/` with Approve once and Deny. (The fake gateway runs nothing.)
2. Press Approve once in the notification. The card goes, and the chat says "Approved once, so I ran it."
3. Now with the window closed: type "approve later", press Enter, and close the window with Ctrl+W within 10 seconds. The notification arrives. Press Deny, then run `lookout`. The chat says "Denied, so I left it alone."

`lookout status` lists anything still waiting, and `lookout approve N` or `lookout deny N` answers it from a terminal.

## O4: the keyring (first pass)

```bash
secret-tool search application lookout
grep -r "$(jq -r .password /tmp/lookout-fixture.json)" ~/.config/lookout ~/.local/share/lookout 2>/dev/null; echo "matches: $?"
```

The first shows one item labelled "Lookout: Fixture gateway". The second should end with `matches: 1` or `matches: 2`, which means the password is nowhere in Lookout's files.

## O5, early look

```bash
ss -ltnp | grep -i lookout; echo "listening: $?"
stat -c '%a %n' "$XDG_RUNTIME_DIR/lookout/control.sock"
```

You should see `listening: 1` (no port open) and `600`.

## What to send back

For each check, pass or fail, and for any failure what you saw. The `hyprctl clients` lines for Lookout help with O1.

## Clean up

```bash
systemctl --user disable --now lookout
rm ~/.config/systemd/user/lookout.service
secret-tool clear application lookout gateway Fixture
rm -r ~/.config/lookout
xargs rm < build/install_manifest.txt
```

Then stop the fake gateway with Ctrl+C.
