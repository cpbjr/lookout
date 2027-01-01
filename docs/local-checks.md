# Checks to run on Omarchy

CI builds Lookout and runs its tests on Arch Linux, but some of the Omarchy acceptance checks need a real Hyprland desktop: the window, the keyboard and clipboard, and notifications. These steps run them on your own machine against Lookout's fake gateway, so nothing touches a real Hermes gateway until you choose to add one.

Phase 2 should pass all of O1 to O8. Each step says what you should see.

## 1. Build and install

```bash
sudo pacman -S --needed base-devel cmake ninja qt6-base qt6-declarative qt6-websockets qt6-svg qt6-wayland qt6-multimedia qt6-multimedia-ffmpeg libsecret gnome-keyring python syntax-highlighting libdatachannel opus speexdsp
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

It makes up a username and password and writes them to that file. Stopped and started again with the same command, it keeps that account, so Lookout signs in again as before. In a second terminal:

```bash
cat /tmp/lookout-fixture.json
lookout add-gateway Fixture http://127.0.0.1:9400 USERNAME-FROM-THE-FILE
```

Paste the password from the file when it asks. You should see "Saved Fixture. The password is in your keyring, not on disk."

## 3. Keep it running in the background

```bash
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
2. Press Approve once in the notification. The card goes, and the chat says "Approved once, so I ran it." If your notification daemon draws no buttons (some third-party ones don't), click the notification instead: it opens the window, and Approve once on the card there does the same.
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

## O5, the service after a crash

```bash
systemctl --user kill -s KILL lookout; sleep 7; systemctl --user status lookout | head -3
lookout status
```

The service is `active (running)` again within a few seconds, and `Fixture: connected`.

## O6: theme and language

With the window open:

```bash
omarchy-theme-set catppuccin-latte
omarchy-theme-set tokyo-night
omarchy-language da
omarchy-language ar
omarchy-language en
```

- Each theme change recolours the window at once, with no restart: a light background with catppuccin-latte, dark again with tokyo-night. Code in a reply ("use tools", then open a step) and the cards stay readable in both.
- In Danish, the window's words change at once ("Besked" in the message box). In Arabic, the window mirrors: your messages on the left, the send button on the left. Back in English, everything reads as before.

## O7: the bar widget

```bash
lookout setup
```

It shows each change and asks before making it: the SUPER + SHIFT + L keybind (unless that key is taken), the bar widget, and the service if it isn't enabled yet. Answer y to each. Then:

- Binoculars show on the right of the bar. Hovering says "Lookout is connected. Nothing waits for you."
- Type "please approve" in Lookout. The bar shows the binoculars with 1 beside them, in the bar's urgent colour, and the tooltip says "1 thing waits for you in Lookout". Answer it, and the count goes.
- Stop the fake gateway with Ctrl+C. Within a few seconds the bar shows an eye struck through, and the tooltip says Lookout can't reach 1 of 1 gateways. Start it again with the same command, and the binoculars come back.
- Click the widget. The Lookout window opens, or comes forward.
- SUPER + SHIFT + L opens it too.
- `systemctl --user stop lookout` dims the widget, and its tooltip says Lookout isn't running. `systemctl --user start lookout` brings it back.

If the widget doesn't show, `omarchy agent look plugin ~/.config/omarchy/plugins/lookout.bar` (on an Omarchy that has it) prints the QML errors it logged; send them back.

## More of Phase 2, in the window

- **Questions:** type "ask me". The message box gives way to a card with three questions, a page each: pick one, pick any (with Something else…), and one to type. Send on the last page. The reply lists what you answered, and the message box comes back. Try again and press Skip: the reply says the questions were cancelled.
- **Password prompts:** type "sudo". A card asks for the administrator password, with the command `apt update` and a masked field. Send stays dim until you type. The reply says "sudo came back with a value." Try "unlock", "save login", "verify code" and "secret" the same way, and Don't Send (or Keep Locked, Don't Save, Skip) once: the reply says it came back empty.
- **Tool steps:** type "use tools". The reply shows "Thinking", then "Let me look.", a row "Ran 2 commands, explored app.ts · 2 s", a row "Edited app.ts" and "Fixed it.". Click the run row to see its steps, and click "Ran npm test" to see its command, error output and exit code. Esc closes it.
- **Notifications while you're away:** type "reply later" and switch to another workspace within 5 seconds. A notification shows "Hermes" and the reply's first words. Coming back to the window takes it away, on a notification daemon that closes notifications when asked. Type "fail please later" and switch away the same way: the chat shows "Partly", then the error in red, and a notification says it couldn't finish.
- **Shortcuts:** press ? outside the message box to see them all. Esc stops a reply while it streams. Ctrl+Shift+D denies the oldest approval.

## O8: install and remove the package

First take away the copy installed under `~/.local`, so the package's is the only one:

```bash
lookout teardown --yes
xargs rm < build/install_manifest.txt
cd packaging/arch
git -C ../.. archive --prefix=lookout-0.1.0/ -o "$PWD/lookout-0.1.0.tar.gz" HEAD
makepkg -si
namcap lookout-0.1.0-1-*.pkg.tar.zst
lookout setup
lookout status
```

- `makepkg -si` builds and installs it with no errors. `namcap` may warn that the bar widget needs Quickshell and `qs.*` modules: those come with Omarchy's shell, so that's expected. It may also say gcc-libs, qt6-svg and qt6-wayland may not be needed: they are (the PKGBUILD says why). Anything else it says, send back.
- After `lookout setup`, the bar widget, the keybind and the service work as in O7, now from `/usr`.
- Then take it all away again:

```bash
lookout teardown
sudo pacman -R lookout
ls ~/.config/omarchy/plugins/lookout.bar /usr/share/lookout /usr/bin/lookout 2>&1 | grep -c "No such file"
grep -c "lookout open" ~/.config/hypr/bindings.lua
```

`teardown` asks before each change. The first count is `3` (all three gone), and the second is `0` (the keybind is out of `bindings.lua`). Your saved gateways stay in `~/.config/lookout` and the keyring until you remove them, as in Clean up below.

## O9: sending while a reply runs (Phase 3)

With the fake gateway from §2, in the window:

1. Send `slow reply`. While it streams, type `also mention the tests` and press Enter. Your words appear under the part of the reply so far, and the reply carries on below them with "Noted: also mention the tests."
2. Send `slow reply` again. While it streams, type `first` and press Ctrl+Enter, then `second` and Ctrl+Enter. A card above the message box reads "2 queued · send after this reply", and neither has a bubble yet. When the reply ends, `first` goes, then `second`.
3. Send `slow reply`, queue two messages with Ctrl+Enter, then press Esc. The card reads "Queue paused · 2 messages" and nothing goes. Resume sends them one after the other.
4. Queue a message, open its ⋯ menu and choose Edit. The message box shows its words and a Cancel button, and Send reads Save. Type something in it first and it comes back after Save or Cancel.
5. Right-click Send with something typed. The menu offers Auto, Steer (and Queue while a reply runs), and Send while replying sets what Enter does. Pick Queue there, then run `systemctl --user restart lookout` and `lookout open`: it's still Queue, and Ctrl+Enter now steers.
6. Queue two messages, run `systemctl --user restart lookout` while the reply runs, then `lookout open`. The two are back, paused, and nothing went while Lookout restarted.

## O10: a message's menu (Phase 3)

With the fake gateway, send `hello` and then `second`, and wait for both replies.

1. Right-click the last reply. Copy message puts the whole reply on the clipboard (paste it somewhere to see), and Copy is there too for a selection.
2. Right-click it again and choose Regenerate. Lookout asks "Replace this reply?" first; Regenerate there removes the reply and a new one streams in its place.
3. Right-click your `hello` and choose Edit. The message box shows `hello`, with "Editing message · later messages will be removed" above it, and Send reads Send edit. Change it and press Enter: Lookout asks "Send edit?", and once you agree everything after it goes and the chat runs again from your edit. Esc instead leaves it as it was, with your draft back.
4. Right-click your message and choose Rewind to here. After the question, everything after it goes, and it runs again.
5. While a reply streams, these menu items are greyed out.
6. Press Ctrl+F and type `hello`. Every match is marked in the chat and the newest more strongly, with "2 of 2" (or however many) beside the field. Enter goes to the one before, Shift+Enter back, and the chat scrolls to each. Accents and case don't matter: `cafe` finds "Café". Esc puts the bar away.
7. Right-click a reply, choose React and pick 👍. A 👍 chip shows under the reply with the accent round it (yours). Press the chip to take it off again. Restart Lookout and the chip is back from the gateway's history.
8. Right-click a reply and choose Read aloud. "Preparing audio…" shows above the message box, then "Reading aloud", with a bar beside the reply, and you hear it in your gateway's voice through mpv. Stop, or Stop reading in the menu, ends it, and so does sending a message. The fake gateway's "voice" isn't real audio, so for this step use your own gateway, with text to speech set up there; without it, Lookout says why it couldn't read aloud.
9. When a reply has a Markdown table, an Expand button sits under it. Press Expand: a Table sheet shows the grid with the introducing words as its title and "N rows · M columns". Press Copy as Text: it reads Copied, and pasting gives tab-separated rows. Press Done.

## O11: the model (Phase 3)

With the fake gateway, the header shows "Sonnet 5 · Medium ▾" beside the status.

1. Press it. A Models window lists Anthropic's models and then ChatGPT or Codex Subscription's, with a check on Sonnet 5. Type `gpt` in the search field: only the GPT ones stay.
2. Pick GPT-5.5. The window closes, "Switching to GPT-5.5…" and then "Model changed to GPT-5.5." show above the message box, and the header reads "GPT-5.5 · Medium".
3. Open it again and pick Opus 4.5. Lookout asks "Change model?" with the gateway's words first; Change model switches.
4. Star a model. It shows under Favorites at the top, and stays there after `systemctl --user restart lookout`.
5. With Sonnet 5 picked, Reasoning and Fast are at the bottom. Set Reasoning to High: the header reads "· High". Turn Fast on: "· Fast" is added.
6. While a reply streams (`slow reply`), pick another model: the notice says it "will be used for your next message."
7. With Sonnet 5 picked, open the model menu. The Price line reads "Price: $3.00 in · $15.00 out ›". Press it: Model Prices opens with Anthropic first, Sonnet 5 marked "✓ This Chat" and "$3.00 in · $15.00 out · $0.30 cached", then ChatGPT or Codex Subscription with "Included" and "Included with your subscription." under it; Anthropic's footer says "Per million tokens.".
8. Type `gpt` in Search Models: only the GPT rows and their section remain. Clear the search. Right-click a row: the model ID is copied. Press Done.
9. On the fake gateway, run `curl -s -X POST http://127.0.0.1:9400/__fixture/prices -d '{"mode": "fallback"}'`, press Refresh in the model panel or reopen Model Prices, and (with internet) the Anthropic rows get list prices from models.dev and say "Per million tokens. List prices from models.dev.". With no internet they read "No price listed" and a line above offers "Try Again" after saying "List prices couldn't be reached.". Set the mode back to `{"mode": "gateway"}` afterwards.
10. Open the model menu again: the Plan line reads "Plan: Weekly · 5% left ›". Press it: Usage & Limits opens. Under At a Glance, Anthropic leads with "Weekly" and "5% left" in orange/red on a bar. Below, Anthropic has Session ("60% left", "resets in 2h") and Weekly ("5% left", "resets in 6d", "On pace to last until it resets"), and ChatGPT or Codex Subscription lists "work" ("86% left", "resets in 6d 5h") and "Account 2" ("Not reported yet").
11. Run `curl -s -X POST http://127.0.0.1:9400/__fixture/usage -d '{"balances": true, "routerBalance": "$12.34", "credits": true}'`, close and reopen Usage & Limits. Under Pay As You Go, OpenRouter reads "$12.34" and Nous Portal "$7.50"; "Balance not reported" folds DeepSeek, and opening it says "Balance not available". Credits shows "Total usable: $7.50".
12. Under This Chat: Context "31%" with "31K of 100K · 69K left · compressed 2×", Tokens "52.1K", Cache "63%", Prompt Cache "Live · 4m", Speed "45 tokens/s", Cost "$0.34" with "$3.00 in · $15.00 out per 1M" under it. Press Full Usage Report: a Usage Report window opens with the gateway's /usage text; press Done.
13. Set `curl -s -X POST http://127.0.0.1:9400/__fixture/usage -d '{"usageFail": true, "billingFail": true}'` and reopen; Check Again shows where balances failed with "Couldn't check" and the gateway's reason. Reset with `{"balances": false, "usageFail": false, "billingFail": false, "routerBalance": null, "credits": false}`.

## O12: photos and files (Phase 3)

You need one photo and one other file, for example a screenshot and a PDF.

1. Press + left of the message box and choose Photos and files…. Your system's file picker opens. Pick the photo and the PDF together. Both show as tiles above the message box. Each says "Uploading…" until it's up, and Send stays off until then.
2. Type `what are these?` and press Enter. Both show in your bubble at once, the photo as a picture and the PDF as a named chip. The reply comes as usual.
3. Press the photo in the bubble. It opens in your image viewer. Press the PDF chip: it opens in your PDF viewer.
4. Take a screenshot to the clipboard (Omarchy's screenshot to clipboard), click the message box and press Ctrl+V. The screenshot goes into the tray. Copy some words instead and press Ctrl+V: the words paste as words.
5. Press the × on a tile: it goes. Then press Enter with only the screenshot in the tray. It sends with no words, and the reply answers what's in the picture.
6. Drag a file from the file manager onto the window. "Drop to attach" shows while you hold it there, and the file goes into the tray when you let go.
7. Run `systemctl --user restart lookout` and open the window. The photos and the PDF chip are still in their bubbles.
8. Press + and choose Link…. Type `example.com/post`: the hint goes back to "The page is fetched…", Attach turns on, and pressing it puts a `example.com/post` chip in the tray. Choosing Link… again and attaching `https://example.com/post` makes no second chip.
9. Press + and choose Folder…. Add Folder opens at the chat's folder, or the gateway's default folder in the bot's own chat, and lists folders only. Open `src` and press Select Folder: a `src` tile joins the tray. Send it with `look`: the fake gateway receives `@folder:src` then a blank line and `look`.
10. Press New Folder: names with a slash (`a/b`) or empty leave Create off with "Enter a single folder name, without slashes."; `notes` makes the folder and opens it. Go up twice with Enclosing Folder and press Show Hidden: `.hermes` appears; Hide Hidden takes it away again. A folder outside the chat's folder sends its absolute path, quoted with backticks when it has spaces. On the chat bubble, a folder shows as a non-tappable row and a link opens in your browser.

## O13: your chats (Phase 3)

Your chats are listed on the left when the window is wide enough. With the fake gateway the list starts empty, so step 1 makes a chat.

1. Press Ctrl+N. The header reads "Hermes · New chat" and the chat is empty. Send `planning a trip to Lisbon`. Once the reply ends, the chat shows in the list under Today, named by your message.
2. Press Hermes at the top of the list. You're back in the bot's own chat, as you left it. Press the Lisbon chat: its two messages come back.
3. Click Search chats above the list and type `fake gateway`. (Ctrl+K, typing `fake gateway` and picking Search what was said does the same.) A search shows the chats that said those words under "In What Was Said", with the words in bold. The bot's own chat is never among them. Press Esc to empty the search.
4. Press Ctrl+B. The list hides and the chat takes the room. Press it again to bring the list back. Make the window narrow: the list covers the chat, and goes once you pick a chat.
5. Run `systemctl --user restart lookout` while the Lisbon chat is open, and open the window. The chat shows again at once from this computer's copy, then the gateway's.
6. Right-click the Lisbon chat in the list. Pin moves it to the top under Pinned. Rename… names it "Lisbon in May", in the list and the header. Mark as unread puts a dot on it, and opening it takes the dot off.
7. Archive takes it out of the list. In ⋯ beside Chats, turn on Show archived chats: it's back under Archived, where Unarchive returns it.
8. Right-click a reply in any chat and choose Branch in new chat. A new chat opens with everything up to that reply, and shows in the list.
9. Right-click a chat and choose Delete…. Lookout asks first; Delete removes it from the list and the gateway. If it was open, the bot's own chat takes its place.
10. With two or more bots on your gateway, a row of bot chips sits between Search chats and the list. Press one bot: only its chats stay. Press All, or the pressed chip again: every chat comes back. With a bot chip pressed, New chat starts a chat with that bot.

## O14: your bots and their heads (Phase 3)

The fake gateway has one bot, Hermes. On your own gateway, every bot shows.

1. The top of the chats list shows each bot with its head: a coloured shape with two eyes, the same shape and colour HQ 2 draws for it (a bot you never gave a face wears HQ 2's default, a soft shape in one of the More icon colours; the default bot's has a small dot by it). The window's header shows the open chat's bot's head beside its name.
2. Press another bot. Its own chat opens and the header shows its name and head. A bot that never had a chat gets one, and it doesn't show among your chats.
3. Send a message. While the reply runs, that bot's head breathes and its row says "Working…".
4. Switch Omarchy's theme between a light and a dark one. The heads are drawn again for the page, the way HQ draws them on each.
5. Right-click a bot and choose Pin. It moves to a tile at the top. Unpin puts it back where it was, under its own heading if HQ filed it under one.
6. Choose Hide from list. It folds away under "Hidden · 1" at the bottom; press that to see it, and Show in list to bring it back. HQ on your phone shows the same, since both live on the gateway.

## O15: threads (Phase 3)

1. Send a message and let the reply finish. Right-click your message and choose Reply in thread. A line over the composer says the next message goes in a thread under it; ✕ takes that away.
2. Choose Reply in thread again and send "and tomorrow?". The main chat stays as it was. A card hangs under your message with the thread's reply, which streams in beside the main chat, so you can send in the main chat while it runs.
3. Press the card. The thread opens as its own chat, with its bot's head in the header, and the fake gateway's reply reads "In this thread: and tomorrow?". Its seed note doesn't show.
4. Back in the main chat, send another message. When its reply finishes, the thread's card folds to one line with its message count.
5. While a reply runs, send a message so it waits in the queue. Open the waiting row's menu: "Send in a thread" is first, and sends it to a thread under the running message instead.
6. Quit Lookout and open it again. The card is still under your message.

## O16: group chats (Phase 3)

The fake gateway needs two more bots and a group chat for this. With it running, in a second terminal:

```bash
curl -s -X POST http://127.0.0.1:9400/__fixture/bots -d '{"research": {}, "otto": {}}'
curl -s -X POST http://127.0.0.1:9400/__fixture/groups -d '{"delay": 1, "rooms": [{"room_id": "r-plans", "owner": "default", "name": "Plans", "members": ["default", "research"], "messages": [["research", "I have the **notes**."]]}]}'
```

Then quit Lookout and open it again, so it reads the bots.

1. Under "Group chats" in the chats list, Plans shows two heads, Hermes's and Research's, and "Research: I have the notes."
2. Press it. It takes the chat's place: the header shows both heads and "Plans", and Research's message sits under its head and name, with **notes** in bold.
3. Send "hi all". "Hermes is replying…" shows over the composer, with Stop beside Send. Hermes answers, then Research, each under its own head and name.
4. Send another message and press Stop at once. The round stops, and Stop goes away.
5. Send one more, then open Hermes's own chat before the answers come. Plans gets a dot and its row shows the last answer. If another window was in front when the answers came, a notification says "Hermes in Plans".
6. Press + beside "Group chats". Name it "Launch", tick Otto and Research, and press Create. It opens, empty, and asks you to say something to its two bots.
7. Right-click Launch: Rename… changes its name; Delete group chat… asks first, then removes it and puts the bot's chat back.
8. Run `curl -s -X POST http://127.0.0.1:9400/__fixture/groups -d '{"approval": "research"}'` and send a message in Plans. Research's turn shows a card, "Research asks to run a command", with `git push origin main`. Allow Once has Research answer "Pushed it."; Deny has it answer "I left it alone."
9. Run `curl -s -X POST http://127.0.0.1:9400/__fixture/groups -d '{"approval": null, "bound": true}'` and send again. After both answers, a line says the bots paused at the round limit. Continue has them answer again.
10. Press ⓘ beside the name. Group info shows both bots; give it a purpose and notes, press Save, and open it again: they're kept.
11. On your own gateway, group chats that Hermes runs there (the kind Hermes Desktop 0.23 makes) show here, and one you make here shows in Hermes Desktop and HQ. If its Hermes is older, + tells you so when you try to make one.

## O17: jobs (Phase 4)

The fake gateway needs jobs for this. With it running:

```bash
curl -s -X POST http://127.0.0.1:9400/__fixture/jobs -d '{"trigger_delay": 2, "jobs": [{"id": "j1", "name": "morning-mail", "prompt": "Summarize my unread mail", "enabled": true, "state": "scheduled", "schedule": {"kind": "cron", "expr": "0 9 * * 1-5"}, "deliver": "local", "profile": "default"}, {"id": "j2", "name": "Weekly review", "prompt": "Review the week", "enabled": false, "state": "paused", "schedule": {"kind": "cron", "expr": "0 16 * * 5"}, "deliver": "local", "profile": "default"}, {"id": "j3", "name": "Backup check", "prompt": "Check the backups", "enabled": true, "state": "scheduled", "last_status": "error", "last_error": "RuntimeError: Disk full. Retry later.", "schedule": {"kind": "interval", "expr": "every 30m"}, "deliver": "local", "profile": "default"}]}'
```

1. Press Jobs at the top of the chats list. It takes the chat's place. Backup check sits under Needs Attention with "Last run failed · Every 30 minutes", Morning mail under Scheduled with "Weekdays at 9:00 AM", and Weekly review dimmed under Paused.
2. Type "week" in the search. Only Weekly review is left, and the count reads "1 of 3 jobs". Clear it.
3. Press Morning mail. Its detail shows its name, "morning-mail" under it, Repeats, Delivers To and the prompt.
4. Press Run Now. It asks "Run “Morning mail” Now?" first. Press Run: the button reads Running… for two seconds, then "Run Started" shows and a run appears under Run History.
5. Press the run. Its chat opens, with the prompt and its answer, and Jobs goes away.
6. Back in Jobs, open Weekly review's ⋯ menu and press Run Now, then Run. It runs and stays paused.
7. Press Pause on Morning mail: it moves under Paused. Resume moves it back.
8. Choose Delete Job… from Backup check's ⋯ menu. It asks first; Delete Job removes it.
9. Press + beside the search. New Job asks for a prompt; Create with none says "Prompt is required." Type one, choose Weekly (Mon is already picked), add Thu, set 7:30, and tick Telegram: the summary reads "Mon and Thu at 7:30 AM", and Run History Only clears itself. Slack is greyed with "set a home channel first". Create shows "Job Created" and the job in the list.
10. Open it and press Edit. The same page opens with what you chose. Change the time to 8:15 and Save: "Job Saved", and Repeats reads "Mon and Thu at 8:15 AM".
11. In New Job, choose Custom and type "nonsense o'clock". Create keeps the page open with "Could not save the job: Invalid schedule …".
12. The list ends with Blueprints, six templates from the gateway. Type "water" in the search: only Hydration & movement is left. Clear it.
13. Press Morning brief. New Job opens with Start from Morning brief and its description under it, a time at 08:00 and deliver on Run History Only; the prompt, schedule and model are gone. Press Create: "Job Created", and the new job is in the list at 8:00 AM daily.
14. In New Job press Morning brief's time up to 07:30, or pick another blueprint: its fields show their labels, choices in words (habit-check-in's Everyday / Weekdays / Weekends, hydration-move's Every 30 minutes / Every hour) and Daily learning's blank example field with its help as the placeholder; Create stays greyed while a required field is blank.
15. Choose Custom from Start from: the normal prompt form comes back. On your own gateway, your gateway's blueprints show, and nothing is created unless you press Create.

## O18: Kanban (Phase 4)

The fake gateway needs the Kanban plugin turned on for this. With it running:

```bash
curl -s -X POST http://127.0.0.1:9400/__fixture/kanban -d '{"on": true, "boards": {"default": {"name": "default", "tasks": [{"id": "t1", "title": "Approve the release notes", "status": "blocked", "assignee": "deploys", "block_kind": "needs_input", "comment_count": 2, "created_at": 1797000000, "model_override": "claude-opus-4-5-20251101", "reasoning_effort": "high", "workspace_path": "/home/hermes/projects/site"}, {"id": "t2", "title": "Cut the 2.4 branch", "status": "todo", "created_at": 1797000000}, {"id": "t3", "title": "Ship 2.3", "status": "done", "created_at": 1797000000, "completed_at": 1797000000}]}, "client-work": {"name": "Client Work", "tasks": [{"id": "c1", "title": "Call One Truss", "status": "ready", "created_at": 1797000000}]}}, "refuse": {"t2": [409, "Cannot move to the target: blocked by a parent task"]}}'
```

Then restart Lookout, or sign in again, so it asks the gateway whether it has Kanban.

1. Kanban shows under Jobs at the top of the chats list. Press it. It takes the chat's place, the header reads Kanban, and the board button reads "Default Board ▾".
2. The chips run Blocked, Triage, Todo, Scheduled, Ready, Running, Review, Done, each with its count and coloured dot. Blocked is picked and its count is red. The row shows Deploys' head, "Approve the release notes", and "Deploys · Needs your input · …" with "Needs your input" in red.
3. Press the ⓘ button. How Kanban Works lists each status with its dot and a line on what it means. Close it.
4. Press the Todo chip. Right-click Cut the 2.4 branch and choose Mark Ready. The card leaves Todo at once, then comes back, and a notice says "Couldn’t Move the Task: Cannot move to the target …".
5. Open the Blocked task's ⋯ menu. Move To lists Triage, Todo, Ready and Done, never Running, Review or Scheduled. Choose Ready: the task moves to Ready.
6. Open its ⋯ menu again. Assign To has a tick beside Deploys. Choose Hermes: its head and name change.
7. Press Done, open Ship 2.3's ⋯ menu and choose Archive. It goes, and "Archived" with Undo shows at the bottom. Press Undo: it comes back.
8. Choose Delete Task… from its menu. It asks "Delete This Task?" first; Delete Task removes it, and the chip reads "Nothing in Done".
9. Type "branch" in Search Tasks. The chip counts follow the search and Todo is picked. Clear it.
10. Press +. New Task opens with Hermes picked under Who Does It. Type a title, pick Ready under Start In, and press Add. The sheet closes, the Ready chip is picked, and the task is in it.
11. Press the board button and choose Client Work. Its one task, Call One Truss, shows under Ready.
12. Press Call One Truss. Its sheet opens with the Ready dot, the title, "The assigned bot picks it up within a minute." and Assigned To. Its details show Model "The bot’s own" and Task ID c1; back on Approve the release notes they show "Opus 4.5 · High", the workspace path (press it to copy the path) and Task ID t1.
13. In the sheet, press Edit under Description, type a line and press Save. The description shows it. Set Priority to 3.
14. Type a comment and press ↑. It shows under Comments as You, Just now, and Activity has "Comment from you" at the top.
15. Open the sheet's status button. Running, Review and Scheduled are greyed. Choose Done: the sheet and the board both show Done.
16. Press ✕. The sheet closes; pressing the task again opens it again.
17. Run this to give a task a problem note and a log:

    ```bash
    curl -s -X POST http://127.0.0.1:9400/__fixture/kanban -d '{"boards": {"default": {"name": "default", "tasks": [{"id": "t1", "title": "Approve the release notes", "status": "blocked", "assignee": "deploys", "block_kind": "needs_input", "created_at": 1797000000, "_log": "reading the notes\nwaiting for an answer\n", "_diagnostics": [{"kind": "needs_input", "severity": "warning", "title": "Waiting on you", "detail": "The worker asked a question it cannot answer itself.", "count": 2, "actions": [{"kind": "unblock", "label": "Unblock"}, {"kind": "cli_hint", "label": "Copy", "payload": {"command": "hermes kanban show t1"}}]}]}]}, "client-work": {"name": "Client Work", "tasks": [{"id": "c1", "title": "Call One Truss", "status": "ready", "created_at": 1797000000}]}}}'
    ```

    Press the board button, choose Default Board, press the Blocked chip and open Approve the release notes. An orange note reads "Waiting on you ×2" with Unblock and "Copies hermes kanban show t1". Press the copy button and paste somewhere: the command is there. The Log tab shows the two log lines. Press the note's Unblock: the task moves to Ready.
18. Open the board button. Delete Board… is greyed on the default board. Choose Rename Board…, type "Releases" and press Rename: the button reads "Releases ▾".
19. Choose Client Work, then Delete Board…. It asks first and says its tasks go with it. Delete Board removes it from the list, and the page moves back to Releases.
20. Open a task. Its Attachments section says "Files you add here go to the bot with the task." Press Add Attachment and pick a small file: the row reads "Adding…", then the file lists with its size, and pressing it opens it in your app. Add the same file again: the second is listed as "name (1).ext".
21. Press Estimate Effort: it reads "Estimating…", then "About 42K tokens · M", and the note under it goes away. Open another task and come back: Estimate Effort is there again.
22. On your own gateway, if it has the Kanban plugin, your boards and tasks show. If it doesn't, Kanban isn't in the chats list.

## O19: Artifacts (Phase 4)

Give the fake gateway a chat that names a few files and a link, and the files themselves:

```bash
curl -s -X POST http://127.0.0.1:9400/__fixture/chats -d '{"s-report": {"title": "The 2.4 report", "last_active": '"$(date +%s)"', "messages": [{"role": "user", "content": "Write the report"}, {"role": "assistant", "content": "Done. The notes are at /home/u/out/notes.md, the plan at /home/u/out/plan.pdf and the old draft at /home/u/out/gone.txt. The release page is https://example.com/releases/2-4. Chart: MEDIA:/home/u/out/chart.png"}]}}'
curl -s -X POST http://127.0.0.1:9400/__fixture/files -d '{"seed": {"/home/u/out/notes.md": "IyBOb3RlcwoKU2hpcCBpdC4K", "/home/u/out/plan.pdf": "JVBERi0xLjcgcGxhbgo=", "/home/u/out/chart.png": "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8DwHwAFBQIAX8jx0gAAAABJRU5ErkJggg=="}}'
```

1. Artifacts shows under Jobs and Kanban at the top of the chats list. Press it. It takes the chat's place, the header reads Artifacts, and after a moment a count such as "5 Items" shows (more if earlier checks left chats that name files), with All picked.
2. Under Images is one tile, the chart (a single pixel, so it looks like a plain square). Below it, under Today, are rows for notes.md, plan.pdf, gone.txt and the release page, each with "The 2.4 report · " and the time.
3. Press Files: only the three files show. Press Links: only the release page. Press Images: only the tile. Press All.
4. Press notes.md. A sheet opens titled notes.md showing "Notes" as a heading and "Ship it." Press Source: it shows the Markdown as written. Press Done.
5. Press plan.pdf. It opens in your PDF viewer (it's not a real PDF, so the viewer may say it's damaged; that it opened is the check).
6. Press gone.txt. A notice says "Couldn’t open gone.txt. This file is no longer on your gateway computer. …".
7. Press the release page's row. It opens in your browser.
8. Open the ⋯ on notes.md and choose Copy Path, then paste somewhere: "/home/u/out/notes.md". Open it again and choose Show in Chat: The 2.4 report opens in place of the page.
9. Press Artifacts, then the chart's tile. A viewer shows it, with Open, Show in Chat and Done. With more than one picture in Artifacts, ‹ and › (or the left and right arrow keys) move between them. Press Done.
10. Type "plan" in Search Artifacts: only plan.pdf shows. Type "zzz": it says No Results for “zzz”. Clear it.
11. Press gone.txt again. After its notice it leaves the day's list, and "Unavailable (1) ›" shows at the end. Press it: gone.txt is listed under Unavailable (1). Press Hide Unavailable. Press ⟳: gone.txt is back in the day's list, to be tried again.
12. Open the ⋯ on plan.pdf and choose Remove…. It asks "Remove “plan.pdf”?" and says the file itself isn't deleted. Press Remove Artifact: it goes, and the count drops by one.
13. Quit Lookout and open it again. Press Artifacts: what was found shows at once, plan.pdf is still gone, and no chat is read again unless it changed.
14. On your own gateway, your bots' pictures, files and links from their recent chats show. Opening a few of them works.

## O20: projects (Phase 3)

Give the fake gateway two projects, a second bot, and chats in a project:

```bash
curl -s -X POST http://127.0.0.1:9400/__fixture/projects -d '{"default": [{"id": "p_site", "label": "Site", "path": "/home/hermes/site"}, {"id": "p_docs", "label": "Docs", "path": "/home/hermes/docs"}]}'
curl -s -X POST http://127.0.0.1:9400/__fixture/bots -d '{"research": {}}'
curl -s -X POST http://127.0.0.1:9400/__fixture/chats -d '{"c-site": {"title": "Fix the header", "cwd": "/home/hermes/site/app", "messages": [{"role": "user", "content": "The header wraps on small screens"}]}, "c-research": {"title": "Read the site docs", "profile": "research", "cwd": "/home/hermes/site", "messages": [{"role": "user", "content": "Summarise the docs"}]}, "c-trip": {"title": "Plan the trip", "messages": [{"role": "user", "content": "Find a cabin for March"}]}}'
```

Then restart Lookout, or sign in again.

1. The top of the sidebar reads Chats and Projects, with Chats picked. It shows the bots, group chats and every chat, as before.
2. Press Projects. The bots and group chats go. All projects lists Docs, then Site with 2 beside it, then Home with the chats in no project. Hovering a project shows its folder.
3. Press Site. A bar reads ‹ Site, and below it are Fix the header (Hermes's) and Read the site docs (Research's): a project is a folder every bot can work in.
4. Press New chat ▾. It lists the bots. Choose Research: a new chat with Research opens, and the header reads Research. Send a message; once the list reads again, it shows under Site.
5. Press ‹. The projects are back. Press Home: only Plan the trip and other chats in no project show. Press ‹.
6. Press Chats: every chat is back. Right-click Plan the trip and open Move to project: it lists Docs and Site, neither ticked. Choose Site. It asks "Move to Site?" with "From Home", "To /home/hermes/site" and what moving means. Press Move: a notice says "Moved to Site", and on the Projects side Site's number goes up by one.
7. Right-click Fix the header: Move to project has Site ticked.
8. On the Projects side, press +. New project's Create stays greyed until there's a name. Type "Research Notes", leave the folder empty and press Create. A notice says "Created Research Notes" and it joins the list (the fake gateway pretends to make ~/Projects/research-notes).
9. Press + again, type "Again" and "/home/hermes/docs" and press Create. It stays open and says that folder already belongs to a project. Press Cancel.
10. Right-click a chat, choose Move to project, then New project…. Make one: once it's made, Lookout asks whether to move the chat into it.
11. On your own gateway, your bots' projects show, each with every bot's chats in it, and moving a chat moves it there in Hermes Desktop too.
12. Open Site on the Projects side. Press ⋯ beside New chat: Sort has By Date ticked, and Default Bot lists Hermes, Research and Ask Every Time. Press Project Settings…: a window titled Project Settings shows Site, Pins Stay in Project, Keep Chats in This Project, Sort and Default Bot.
13. Turn on Pins Stay in Project and close the settings. Right-click Fix the header and choose Pin in Project: it moves under Pinned with 📌. Press ‹, then Chats: Fix the header is not pinned there. Open Site again: it is still pinned. Turn Pins Stay in Project off and press Unpin: it leaves Pinned, and nothing is sent to the gateway.
14. In Project Settings (or ⋯ › Default Bot) pick Research for the Site project and close it: New chat no longer has ▾. Press it: a new chat with Research opens in /home/hermes/site. Pick Ask Every Time: New chat ▾ lists the bots again.
15. Choose ⋯ › Sort › Newest: Site's chats are one list, newest first, with no date headings. Choose Sort › By Date: the date headings are back.
16. Turn on Keep Chats in This Project and press ‹, then Chats: Site's chats are gone from the list. Search for Fix the header and the chat still shows. Clear the search; Home still has Plan the trip. Turn Keep Chats in This Project off.
17. On the Chats side, press ⋯ beside New chat and tick Group by project: chats are grouped under Site and any other project, with Home last. Quit and reopen Lookout: Group by project and the project's choices, sort and pins are still set.
18. With more than five chats in one project, Group by project shows the first five and a row under that heading that says how many more, such as "Show 2 more". Press it: the rest of that project's chats show, then "Show less". Press Show less: it's back to five. Turn Group by project off and on: the cap is back.

## O21: capabilities (Phase 4)

Give the fake gateway a few skills, a tool, a connector and a plugin, and one skill the gateway refuses to change:

```bash
curl -s -X POST http://127.0.0.1:9400/__fixture/capabilities -d '{"default": {"skills": [{"name": "arxiv", "description": "Search and read arXiv papers", "category": "research", "enabled": true, "usage": 12, "provenance": "bundled", "content": "---\nname: arxiv\n---\n# arXiv\n\nRead the papers."}, {"name": "blender", "category": "creative", "enabled": true, "provenance": "hub", "content": "---\nname: blender\n---\n# Blender\n\nUse Blender."}], "official": [{"name": "pdf-tools", "description": "Read PDFs", "category": "productivity", "identifier": "official/productivity/pdf-tools", "installed": false}, {"name": "ascii-art", "description": "Make art", "category": "creative", "identifier": "official/creative/ascii-art", "installed": false}], "toolsets": [{"name": "web", "label": "🌐 Web", "description": "Search and read the web", "enabled": true, "configured": true, "tools": ["web_search", "web_extract"]}, {"name": "image_gen", "label": "🎨 Images", "enabled": false, "configured": false, "tools": ["image_generate"]}], "servers": [{"name": "github", "url": "https://api.github.example/mcp", "enabled": true, "status": "ok", "tools": 3, "test_tools": [{"name": "create_issue", "description": "Open an issue"}, {"name": "list_issues", "description": "List issues"}, {"name": "delete_repo", "description": "Delete a repository"}]}, {"name": "docs", "url": "https://docs.example/mcp", "enabled": true, "status": "failed", "detail": "The server refused the connection.", "tools": 0, "test_ok": true}, {"name": "kanban", "source": "plugin", "plugin": "kanban", "enabled": true, "status": "ok", "tools": 4}], "plugins": [{"name": "web-clipper", "key": "catalog:web-clipper", "version": "1.4.0", "description": "Save pages to notes", "source": "catalog", "status": "disabled", "update_available": true, "catalog_version": "1.5.0", "catalog_sha": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", "consent_delta": ["+ tool: clip_page", "+ hook: on_session_start"], "settings_schema": [{"key": "region", "type": "string", "label": "Region", "description": "Where to clip", "required": true, "value": "us"}, {"key": "limit", "type": "number", "label": "Limit", "value": 5}, {"key": "verbose", "type": "boolean", "label": "Verbose", "value": false}, {"key": "token", "type": "secret", "label": "Token", "env": "CLIPPER_TOKEN", "has_value": true}]}, {"name": "git-plugin", "key": "git:git-plugin", "version": "0.2.0", "description": "Made from Git", "source": "git", "status": "enabled"}]}, "refuse": {"blender": [409, "blender is locked by the admin"]}}'
curl -s -X POST http://127.0.0.1:9400/__fixture/connector-config -d '{"servers": {"github": {"url": "https://api.github.example/mcp", "tools": {"exclude": ["delete_repo"]}}, "docs": {"url": "https://docs.example/mcp", "headers": {"Authorization": "Bearer ghp_FIXTURESECRET0123456789"}, "auth": "oauth"}}, "logs_agent": ["2026-10-12 09:14:02 WARNING mcp: docs: started token=secret999"]}'
```

1. Capabilities shows under Artifacts at the top of the chats list. Press it. It takes the chat's place, the header reads Capabilities, and Bot shows the bot in use with Skills picked.
2. arxiv is first, with "research · used 12×" under it, then blender. Both switches are on.
3. Turn arxiv off. The switch flips at once and stays off. Turn blender off: it flips back, and a notice says "Couldn’t Change blender: blender is locked by the admin".
4. Type "arx" in Search Skills: only arxiv shows. Clear it.
5. Press arxiv: its page opens with the title arxiv, its body "# arXiv" and "Read the papers." (no front matter), and Turned On on. The switch turns it off and on. There is no Uninstall for a bundled skill. Press ‹ Skills to go back.
6. Press blender: Uninstall is there. Press it: "Uninstall blender?" asks; Cancel keeps it, then Uninstall again and press Uninstall: it reads "Uninstalling…", the page closes, and the list has arxiv only.
7. Under Available from Hermes, ascii-art and pdf-tools show A–Z (an installed official skill is left out). Press Get by ascii-art: "Install ascii-art for Hermes?" asks with "Hermes can use it in new chats. The gateway downloads it and checks it before it is installed."; Cancel changes nothing. Get again and press Install: "Installing ascii-art…" with "For Hermes. This can take a minute." and a spinner shows, then "Installed ascii-art" with "Hermes can use it in new chats." on a green check, and ascii-art moves to Installed, on. Press the Installed ascii-art notice: it disappears.
8. To check a refused install, tell the fake gateway to fail the next one with a scan-block line: `curl -s -X POST http://127.0.0.1:9400/__fixture/skill-hub -d '{"install_outcomes": {"official/productivity/pdf-tools": {"exit": 1, "lines": ["Fetching…", "Not installed: the security scan found 2 high-risk pattern(s) in pdf-tools.", "Hermes never installs unverified skills with high-risk findings."]}}}'`. Press Get by pdf-tools and Install: the notice says "Couldn’t Install pdf-tools: The security scan flagged 2 items to review and the skill comes from an unverified source. Read the scan before deciding whether to trust the author." and pdf-tools stays under Available.
9. Give the fake gateway tool setup answers and yearly tool calls:

   ```bash
   curl -s -X POST http://127.0.0.1:9400/__fixture/tool-usage -d '{"tools": [{"tool": "web_search", "count": 1200}, {"tool": "web_extract", "count": 34}]}'
   curl -s -X POST http://127.0.0.1:9400/__fixture/toolset-config -d '{"reset": true, "configs": {"default": {"web": {"name": "web", "has_category": true, "active_provider": "Firecrawl", "active_search_backend": "firecrawl", "active_extract_backend": "firecrawl", "providers": [{"name": "Firecrawl", "badge": "", "tag": "Search and read pages", "is_active": true, "status": "needs_keys", "post_setup": null, "requires_nous_auth": false, "web_backend": "firecrawl", "capabilities": ["search", "extract"], "env_vars": [{"key": "FIRECRAWL_API_KEY", "prompt": "Firecrawl API key", "url": "https://firecrawl.dev", "is_set": false}]}, {"name": "DuckDuckGo", "badge": "free", "tag": "Search only", "is_active": false, "status": "needs_setup", "post_setup": "ddgs", "requires_nous_auth": false, "web_backend": "ddgs", "capabilities": ["search"], "env_vars": []}]}, "image_gen": {"name": "image_gen", "has_category": true, "active_provider": "FAL", "providers": [{"name": "FAL", "is_active": true, "status": "ready", "web_backend": "fal", "env_vars": []}]}, "terminal": {"name": "terminal", "has_category": false, "providers": []}}}, "models": {"default": {"image_gen": {"name": "image_gen", "has_models": true, "provider": "FAL", "current": "flux-pro", "default": "flux-schnell", "models": [{"id": "flux-pro", "display": "FLUX Pro", "speed": "~6s", "strengths": "Photoreal", "price": "$0.05"}, {"id": "flux-schnell", "display": "FLUX Schnell", "speed": "~1s"}]}}}, "terminal": {"active": "local", "backends": [{"name": "local", "label": "Local", "description": "Run on the gateway computer.", "status": "ready", "detail": ""}, {"name": "docker", "label": "Docker", "description": "Run in a container.", "status": "needs_setup", "detail": "Docker CLI not found — install Docker Desktop, docker-ce, or Podman."}]}}'
   ```

   Press Refresh, then Tools. Web is first with "1.2K uses · Needs keys" (Needs keys in orange), Images shows "1 tool"; the emoji are gone from the names. Press Sort: Most Used shows A–Z checked after choosing it, then Most Used again; set the usage endpoint to fail (`curl -s -X POST http://127.0.0.1:9400/__fixture/tool-usage -d '{"fail": true}'`), press Refresh: the list is A–Z with no error and Most Used is greyed out; set `"fail": false` and Refresh. All Tools turns the off tools on; turning it off asks "Turn off all tools for Hermes?" first. Press Web: its page shows "Search and read the web.", On for Hermes, Tools "2 Tools" (web_search ×1.2K first), Runs On with Firecrawl Needs keys and DuckDuckGo free / Setup required, and the footer "Search: firecrawl · Extract: firecrawl". Press Use for Search: the footer reads "Search: ddgs · Extract: firecrawl". Press Info by DuckDuckGo and Run Setup: "Installing…" then "Setup complete" / "ddgs installed." and "Run Setup Again". Press Firecrawl API key: paste a test key and Save: the row reads Set and Back on Tools, Web loses Needs keys; open it again and Remove asks "Remove FIRECRAWL_API_KEY?" before removing. Press Images: its Model section lists FLUX Pro and FLUX Schnell (default), and choosing FLUX Pro says "FLUX Pro applies to new chats." Press Terminal: Docker asks "Select Docker anyway?" with its missing-setup sentence; Select Anyway shows the red footer and Use Local fixes it. Press Computer Use and Browser: each has its setup sentence and no switches for those panels.
10. Press Connectors. github shows "Connected · 3 tools" and api.github.example, docs shows "Couldn’t connect", and kanban shows "Connected · 4 tools" with "Provided by the kanban plugin." Turn github off: it shows Off and its Tools section says "github is off." / "Turn it on with the switch above to read the tools it brings.". Turn github back on and press github: Tools reads "3 Tools" with create_issue and list_issues on and delete_repo off; turn list_issues off: the bottom bar reads "2 tools off, none back on". Press Discard: list_issues is on again. Turn it off and press Save changes: the bar goes, the fixture’s github entry has tools.exclude ["list_issues", "delete_repo"], and ⋯ › Refresh Tools re-reads the list. Press docs: its page reads docs, "Couldn’t connect" and "The server refused the connection.", with On for Hermes on and Remove docs. Press Try Again: the button reads "Checking…", then the page reads "Connected · 1 tool". Press Advanced: Configuration shows the entry with "••••••" where the Authorization value was and no secret; press Copy and paste: it has no secret. Press Logs: the docs line shows with "token=••••••", and ‹ Advanced then ‹ docs go back. Press Remove docs: "Remove docs?" asks with "Hermes stops using it. Nothing else is deleted from the computer running Hermes."; Cancel keeps it, then Remove again and press Remove: the page closes and docs is gone from the list. Press kanban: it says "Provided by the kanban plugin." with no Remove; press Open Plugins and Plugins opens. Press Connectors.
11. Press Add Your Own…: Add a Connector opens with Name, Type Web Address, URL and Sign-In None, and Add is off. Type "Bad Name": red "Names use 1-64 letters, digits, dots, dashes, or underscores." Type "github": red "That name is already used." Type "notes", URL "http://127.0.0.1:10010/__mcp/notes", pick Bearer Token, type a test token in Token (masked) and press Paste; press + Add Header and type X-Trace and 1. Press Add: "Adding…" shows, the form closes, notes opens with "Connected · 3 tools", and back on Connectors the notice says "Saved. Its tools load in new chats." with ×. Press Add Your Own…, switch to Command: the note reads "A program on the computer running Hermes."; press Cancel: "Discard this connector?" asks; Keep Editing stays, then Cancel again and Discard closes the form.
12. Press Plugins. web-clipper shows 1.4.0 and "Update available", and git-plugin 0.2.0. The footer says plugin changes take effect after a restart.
13. Press web-clipper: its page opens with "Save pages to notes", Version 1.4.0, From the Hermes catalog and On for Hermes off. Turn it on: a notice says it's on and to restart your gateway. Press Update to 1.5.0: "web-clipper asks for more" shows "The new version adds things the installed one does not have. Apply it only if you trust them:" and both delta lines; Cancel keeps it, then Update again and Apply Update: a notice says "web-clipper updated. Restart your gateway to apply." and the page reads Version 1.5.0 with no Update. Press ‹ Plugins.
14. On web-clipper, Settings shows Region (us), Limit (5), Verbose (off) with "(optional)" and Token with "•••••••• (set)". Type "eu" in Region, turn Verbose on, type "abc" in Limit and press Save Settings: "Limit: expected a number" shows and nothing is saved. Change Limit to 10, type a token in Token and press Save Settings: a notice says "web-clipper settings saved." and the page reads Region eu. Press ‹ Plugins.
15. Press git-plugin: its page reads Version 0.2.0 and Installed from Git, with Uninstall (not for web-clipper). Press Uninstall: "Uninstall git-plugin?" asks with "This deletes the plugin’s files from Hermes on your gateway. You can install it again later."; Cancel keeps it, then Uninstall again and confirm: a notice says "git-plugin uninstalled. Restart your gateway to unload it." and the list loses it.
16. Press Install from Git. Install Plugin says "Install only from sources you trust. A plugin is code that runs on the computer running Hermes." Type "--upload-pack=x" in Repository: red "That doesn’t look like a repository address." and Install is off. Type "http://10.0.0.5/x.git": orange "This URL uses an insecure or local scheme. Prefer https:// or git@ for production installs." and Install is on. Type "https://github.com/example/notes-sync" and press Install: "Install This Plugin?" asks "Hermes will download https://github.com/example/notes-sync and run its code on the computer running Hermes for Hermes."; Cancel keeps the form, then Install again and confirm: "Installing…" shows, the page returns to Plugins, the notice says "Installed “notes-sync”." with "Restart your gateway to finish.", and notes-sync is in the list. Press Install from Git again and the same repo: "notes-sync is already installed. Turn on Replace If Already Installed to install it again."; press ‹ Plugins.
17. Pick another bot under Bot: its own lists show.
18. On your own gateway, each bot's real skills, tools, connectors and plugins show, and turning one off there turns it off in Hermes Desktop too. Open a connector that says Needs sign-in and press Sign In: the browser opens its authorize page, the button reads "Signing in…", and after you approve its tab says "Signed in" and the page reads "Connected · 3 tools" (or its tool count). Press Back before approving: the browser sign-in is cancelled and no alert shows.

19. For Connect Apps, start the Composio stand-in in another terminal and point Lookout at it (or use your own free key and skip this line):

   ```bash
   python3 tests/fixtures/gateways/composio-mock.py --port 10012
   systemctl --user set-environment LOOKOUT_COMPOSIO_BASE=http://127.0.0.1:10012
   systemctl --user restart lookout
   ```

   Open Capabilities and press Connect Apps. The header reads Connect Apps and the setup screen says "Let your bots use your apps". Type `short` and Continue: "Key Not Accepted" / "That doesn’t look like a Composio key." no request is made. Type `ak_mock_dispatch` and Continue: the setup screen gives way to Home with "Connect your first app", Popular tiles with the stand-in's real logos, and the six categories under Browse. The key now lives in the keyring (`composio.api-key`), and nothing was written to the fake gateway.
20. Seed connected apps with `curl -s -X POST http://127.0.0.1:10012/__seed -d '{"accounts": [{"toolkit": "gmail", "status": "ACTIVE", "created_at": "2026-09-29T20:00:00Z", "email": "jordan.lee@gmail.com"}, {"toolkit": "slack", "status": "EXPIRED", "reason": "Token expired"}]}'`, leave Connect Apps and come back: Home says "2 apps connected", Connected lists Gmail and Slack, Slack reads "Needs a new sign-in" in orange, and Popular no longer offers Gmail. Search `slack`: one result; `zzzz`: "No Results for “zzzz”". Press Browse › All Apps: the page reads All Apps, and Show More adds rows without duplicates; a seeded hidden app (`"needs_own": ["twitter"]`) is left out.
21. Press the Bots row. "All Bots" is off and every bot has a switch. Turn on Atlas: Atlas gets Composio with `${COMPOSIO_API_KEY}` as its header (never the key itself), its key goes to its own env, and the record is written only after the gateway reloads. Return Home: the Bots row reads "Used by Atlas" and "1 of 4 bots". Turn on All Bots: the record says all bots, every bot gets Composio, and a bot made later in another window gets it by itself while All Bots is on. Turn one bot off by hand: it stays off while All Bots is on. Turn All Bots off: each bot keeps its switch.
22. Open GitHub from Popular and press Connect GitHub: your browser opens the consent page, and after Allow the page says Connected, Home counts it, and the composer is untouched. Deny a sign-in: "The user denied access." Close the browser tab without approving: "Sign-in not finished. Tap Connect to try again." Press Connect again and Allow: Connected.
23. On a connected app, What Your Bots Can Do lists actions and See All Actions opens the full list with search. Press a Try It row: the page closes, that bot's chat opens, and the prompt is in the composer without being sent; with text already in the composer the prompt is added on a new line.
24. On Gmail's page with two accounts, Account lists each: an unnamed one takes its address from the app, and Add Another Account asks for a short name (try `Work`). The app asks Composio for a multi-account session when the older one wasn't, moves every bot with Composio to it before updating the gateway record, and the second account is listed as "Work" with its address under it. Each row's ⋯ offers Rename and Disconnect; opening an account shows Email, Name in Gmail, Connected, the small Composio code, and Disconnect This Account.
25. Press Disconnect Gmail (asked first, "Disconnect Gmail?"): the page returns to Connect Gmail and Home drops it. Open the Connect Apps account menu (⋯): it shows "Composio Key · •••• atch". Press Remove Composio, confirm: every bot loses Composio and its key, the gateway record is cleared, the keyring forgets the key, the setup screen returns, and if a bot refused, the notice says "Removed From This Computer Only" with the reason.
26. On your own gateway with your own Composio key, the real apps, accounts and names show as in Hermes HQ, and Try It fills your bot's chat without sending.

## O22: settings (Phase 4)

The fake gateway needs nothing extra for this one.

1. Settings shows under Capabilities at the top of the chats list, and Ctrl+, opens it too (it's in the ? overlay as Open Settings). It takes the chat's place and the header reads Settings.
2. The top card shows Fixture with a green dot, "Connected · 1 Bot · Hermes 0.22.3" and its address.
3. Under Gateways, Fixture has a ✓. With a second gateway saved by `lookout setup`, it shows too; pressing it switches, as Ctrl+G does.
4. Under Bots, press the first bot. Edit Bot opens with its title and description. Save is off until you change one. Change the description and Save: the dialog closes, and opening it again shows the new description.
5. Change the title too and Save: the bot's name in the chats list and the header changes to the new title.
6. Press New Bot…. Type `default` as the name: "An agent named “default” already exists." shows and Create stays off.
7. Type `Scout` as the name, "Finds leads" as the description, and Create. The dialog closes, Settings gives way to Scout's chat, and Scout gets a first message from you, "Hey, tell me about yourself!", and answers it. Scout is in the bots list.
8. About shows Lookout's version, GPLv3, and that the look follows your Omarchy theme.
9. On your own gateway, the version is your Hermes version, and a bot made here shows in Hermes Desktop with the same name and description.

## O23: diagnostics (Phase 4)

1. In Settings, press Diagnostics › under About. The header reads Diagnostics, and ‹ Settings at the top goes back.
2. App shows Lookout's version, Qt 6.12.1, Display wayland and Desktop Hyprland.
3. Gateway shows Fixture, its address, Hermes 0.22.3, State Connected, Connection attempts 1 and Reconnects since launch 0. Recent reconnects says "None since launch."
4. Startup shows Window ready, First connection and Sign-in and connection, each in ms.
5. Stop the fake gateway for a few seconds and start it again (Ctrl+C, then the same command). Open Diagnostics again: Reconnects since launch is 1, and Recent reconnects lists "Connected in … ms" with its time, under a "Failed: …" line if a try failed while it was down. Recent errors lists the failure to reach Fixture.
6. Stability, this build shows Crashes caught by Lookout 0; if Lookout stopped answering for more than two seconds it also lists Lookout stopped responding and Longest unresponsive stretch.
7. Press Copy Diagnostics. It reads ✓ Copied for 2 seconds. Paste it in a text editor: it starts "Lookout diagnostics" with the time, then each section, and no password, cookie or web-address query is in it.
8. Restart Lookout with `systemctl --user restart lookout` and open its window again. Diagnostics lists that same error under Before the last launch.
9. In a terminal, run `lookout doctor`. Each check line starts ✓ or ! (✗ if something needs fixing), covering the gateways file, the keyring, whether Lookout is running and the active gateway, with Stability, this build and the diagnostics report under them. `lookout doctor --json` prints the same as JSON.

## O24: status & maintenance and usage (Phase 4)

The fake gateway needs nothing extra for this one.

1. Settings shows Status & Maintenance › and Usage › under the gateway card. Press Status & Maintenance ›. The header says Status & Maintenance, and ‹ Settings goes back.
2. System shows Version "Hermes 0.22.3+fixture", Messaging Gateway Running, Active Sessions 2 and Hermes Updates "3 Updates Available". The platforms are API Server and Telegram with a green dot, and Discord with a red dot, "Error" and "token rejected" under it.
3. Recent Logs shows four lines. Press Errors: only the "token rejected" line is left. Press Warnings: the warning and the error. Press All: four again.
4. Press Run Doctor. It says Running… for a moment, then "Finished with Problems" in red, with the doctor's lines under it ending "✗ provider openai: no API key". Security Audit says Finished with "No risky settings found.", and Create Backup with "Wrote ~/.hermes/backups/hermes-backup.zip".
5. Press Restart Gateway. It asks "Restart Gateway?" first. Press Restart: it says Restarting…, the connection drops for a moment (the header shows it), then it says Gateway Restarted and the chat is connected again by itself.
6. Press Update Hermes and then Update. It says Updating…, then Hermes Updated. Hermes Updates now reads Up to Date and Update Hermes is greyed out. Restart the fake gateway to see "3 Updates Available" again.
7. Go back and press Usage ›. 30 days is picked, with Tokens, Sessions and Est. Cost ($12.60), a bar for each day under Daily Tokens, "Most on …" under the bars, By Model with two models and Top Skills with arxiv and blender. Hover a bar: its day and tokens show.
8. Press 7 days: seven bars, and Est. Cost reads $2.94. Press 90 days: ninety thin bars.
9. On your own gateway, the platforms are the ones Hermes Desktop shows, and Run Doctor's lines match `hermes doctor` in a terminal there. Try Restart Gateway there only when no bot is in the middle of a job.

## O25: spawn tree (Phase 4)

Give the default bot two subagents, one started by the other, and pause new ones:

```bash
now=$(date +%s); curl -s -X POST http://127.0.0.1:9400/__fixture/delegation -d '{"default": {"paused": true, "active": [{"subagent_id": "a1", "goal": "Survey the papers", "model": "claude-sonnet-5", "tool_count": 3, "started_at": '$((now - 130))', "status": "running"}, {"subagent_id": "a2", "parent_id": "a1", "goal": "Read one paper", "status": "queued"}]}}'
```

1. In Settings, press Spawn Tree › beside Status & Maintenance. The header says Spawn Tree, and the line at the top right reads "2 subagents · 1 active".
2. "New subagents are paused on this gateway." shows in orange.
3. Under the bot's name and "Chat": "Survey the papers" with a green dot and "Claude Sonnet 5 · 3 tools · running 2m 10s", the time counting up as it reads again. "Read one paper" is indented under it with "queued".
4. Clear them with `curl -s -X POST http://127.0.0.1:9400/__fixture/delegation -d '{}'`. Within a few seconds the page says "No Live Subagents".
5. On your own gateway, ask a bot for something it splits among helpers: they show here while they run, and pressing one opens the chat that started it.

## O26: slash menu (Phase 3)

The fake gateway lists a few commands (/new, /retry, /compress, /status, /reasoning) and one skill (/release-notes).

1. In the chat's message field, type `/`. A list opens above the field: Session with /new, /retry, /compress and /status, Configuration with /reasoning, and Skills with /release-notes, each with what it does. /model isn't listed, since the model menu in the header does that.
2. Type `comp`: only /compress is left, with "Manually compress conversation context · [focus topic]".
3. Press Tab: the field reads "/compress " with the cursor after the space, and the list closes. Typing keeps working; the field never loses focus.
4. Clear the field and type `/reasoning h`: Options lists high and hide. Press Down twice and Enter: the field reads "/reasoning hide".
5. Clear the field and type `/st`, press Down, then Enter: /status is sent at once, and the field is empty.
6. Type `/zzz`: "No matches." Press Esc: the list closes and what you typed stays. Typing `hello /st` opens nothing.
7. Click a row instead of using the keys: it does the same as Enter.
8. Send `/compress the plan`. Nothing goes to the bot: a boxed row reads "/compress", "Compressed 12 messages" and "48.2k → 9.1k tokens" in a fixed-width font. `/status` answers with the session and model the same way. Send `/compress` during a reply: it says "Wait for this reply to finish, then compress."
9. Send `/release-notes v2`. Your bubble reads "/release-notes v2" and the bot answers it, as a skill does.
10. Send `/nope`: a row says "Couldn’t run /nope: unknown command: /nope". Send `/new`: a new chat with the same bot opens.
11. On your own gateway, type `/`: your Hermes' own commands and skills are listed. Send `/compress` in a long chat: the row says what Hermes compressed, and the chat carries on from there.
12. On the fake gateway, send `/profile`: "This chat is with Hermes."; `/profile research`: "To talk to another bot, pick it from Bots."; `/skin`, `/wake`, `/voice`, `/browser`, `/pet`: each answers its own line in a boxed row, with no gateway call.
13. Switch the composer to Queue and send `/status`: it answers at once in its boxed row, and nothing appears in the queue card (nor goes to the bot as words).
14. Send `/btw what's the port?` while a reply runs: the row says "Asking on the side… the answer will show here." and the reply keeps streaming. Run `curl -s -X POST http://127.0.0.1:9400/__fixture/emit -d '{"type": "btw.complete", "payload": {"task_id": "side-1", "text": "**8080**.", "question": "what's the port?"}}'`: the start row becomes "By the way: what's the port?" opened on the Markdown answer. Do the same with `/bg run the tests` and `background.complete` (`side-2`, text `Built.`): its row lands closed as "Background task finished: run the tests".
15. Send `/resume`: the sidebar opens with Search chats focused. Send `/resume zebra` with a chat named Zebra: that chat opens. Send `/resume qqqq`: "No chat matches “qqqq”.".
16. In a chat with messages, send `/branch fix`: a copy opens with "fix" as its title (or "(branch)"), and going back to the old chat shows "Branched to a new chat.".
17. While a reply runs, send `/queue first prompt` and `/queue second prompt`: both show "Queued: …" rows and join the queue card. Send `/queue list` to number them; `/queue edit 1 edited`, `/queue move 2 1`, `/queue rm 1`, and `/queue clear` change the queue card to match. `/queue hello` while idle sends "hello" as the next message; `/q` does the same as `/queue`.

## O27: webhooks (Phase 4)

The fake gateway has two webhooks: github-push (on) and alerts (off).

1. In Settings, press Webhooks ›. The header says Webhooks. Subscriptions (2) lists github-push with "push → GitHub Comment" and "Review new pushes", and alerts with "All Events → Telegram", its switch off.
2. Turn alerts on: the switch stays on. Press Copy URL on github-push and paste somewhere: it reads http://127.0.0.1:8644/webhooks/github-push.
3. Press + New Webhook, type `deploys` as the name and press Create. "Webhook Created" shows its URL and the secret whsec_fixture_secret; clicking outside it or pressing Esc doesn't close it. Copy the secret, then press Done. deploys is in the list, and the secret is nowhere on screen.
4. Press + New Webhook again with `deploys`: "A webhook with that name already exists." Cancel.
5. Press Delete on deploys: it asks "Delete Webhook?" first. Press Delete: the row goes.
6. Turn the receiver off with `curl -s -X POST http://127.0.0.1:9400/__fixture/webhooks -d '{"enabled": false}'` and open Webhooks again: "Webhook Receiver Is Off" with Turn On Webhooks. Press it: the card goes, and an orange line says the gateway still needs a restart.
7. On your own gateway, your webhooks are the ones in Hermes Desktop, and one made here fires when its service sends an event.

## O28: messaging (Phase 4)

The fake gateway has four apps: Slack (connected), Telegram (needs setup), Email (off) and Discord (an error). On Slack, Ana and Ben have asked to message the bot and Cy may.

1. In Settings, press Messaging ›. The header says Messaging. Slack has a green dot and Connected, Telegram says Needs Setup, Email says Off, and Discord has a red dot and "token rejected".
2. Open Slack. Bot Token reads "Set · xoxb-…a1b2". Press Test Connection: "Connected as @hermes" in green.
3. Under Who Can Message This Bot, Ana shows "Waiting · 3 min ago" and Ben "Waiting · just now". Press Approve on Ana: she moves to Approved. Press Remove on Cy: it asks "Remove Cy?" first. Press Remove: Cy goes.
4. Press ‹ Messaging, then open Telegram. Bot Token reads Not Set. Press it: the box hides what you type. Type `12345:abcdef` and press Save: an orange line says to restart your gateway, and the row reads "Set · 123…".
5. Turn On on: the switch stays on. Tick Advanced: Home Channel shows. Press Bot Token again and press Remove: it reads Not Set again.
6. Press Test Connection: red words, with no key in them.
7. Press Setup Guide ↗: your browser opens the guide. ‹ Messaging, then ‹ Settings, goes back.
8. On your own gateway, the apps and keys match Hermes Desktop's Messaging page, and a change here shows there.

## O29: Ctrl+K search (Phase 4)

1. Press Ctrl+K. A window opens over the chat with a search box and a line saying what you can find. Press Esc: it closes. Ctrl+K again opens it, and Ctrl+K once more closes it.
2. Press Ctrl+K and type `web`. Under Go To, Webhooks is first. Press Enter: Webhooks opens under Settings.
3. Press Ctrl+K and type `rest`. Under Actions, Restart Gateway shows with your Hermes version beside it. Pick it with the arrow keys and Enter: Status & Maintenance opens, where Restart Gateway still asks first.
4. Press Ctrl+K and type `hermes`. Under Bots, Hermes shows. Pick it: its chat opens.
5. Press Ctrl+K and type a word from a chat's title: the chat shows under Chats with its bot and when it last spoke. Pick it: it opens.
6. Press Ctrl+K and type `zucchini`: "No Results for “zucchini”", and below it Search what was said for “zucchini”. Press Enter: the sidebar opens with `zucchini` in its search.
7. Type `new chat` after Ctrl+K and press Enter: a new chat starts. Type `new bot`: the New Bot window opens in Settings.
8. Hover a row: it lights up, and a click opens it.

## O30: Star Map (Phase 4)

The fake gateway's map has 61 skills in 12 categories, a memory, and two memory notes.

1. In Settings, press Star Map ›. The header says Star Map, and the line under it reads "61 skills across 12 categories". The map shows twelve coloured clusters on a ring, each named, with faint lines between some stars; a few stars have a ring around them (pinned).
2. Drag the map: it moves. Scroll up over it: it zooms in where the pointer is; past about 1.6× the stars show their names. The + and − buttons zoom too, and ⤢ shows the whole map again. On a touchpad, pinch zooms.
3. Double-click a cluster: the map zooms to it.
4. Click a star: a window shows its name, what it is (such as "Skill · Coding · Not used yet · Active · Made by Hermes") and "How to do skill-…, step by step." Press Done.
5. Pick Used in the filter: fewer stars, and the line under the title counts fewer skills. Pick Learned, then All again.
6. Press List: skills grouped by category ("Coding · 6" and so on), most used first, then Memory with two notes. The long note shows four lines and Show More; press it to read the rest.
7. Run `curl -s -X POST http://127.0.0.1:9400/__fixture/graph -d '{"nodes": 2000}'` and press Refresh: the map still moves and zooms smoothly with 2,000 stars. Then `-d '{"nodes": 0}'` and Refresh: "Nothing Learned Yet".
8. On your own gateway, the clusters match your bot's skills, and the counts match Hermes Desktop's Memory Graph.
9. Pick List, quit Lookout and open it again, then open Star Map: it still opens as List. Pick Map again and reopen: Map.

## O31: Import Sessions (Phase 4)

The fake gateway has 120 made-up Claude Code and Codex conversations, one of them already in Hermes.

1. In Settings, press Import Sessions ›. The header says Import Sessions; the page says "Reading from fixture-box" and lists 50 conversations, each with its title (or "Claude Code" or "Codex" when it has none), "project1 · 5 messages · <when>" and two lines of what was said. At the bottom: "Some logs were empty, unreadable, or too large to preview."
2. Press Load More Sessions twice: 120 in all, and the button goes.
3. Press Codex: only Codex ones (40). Type `page 9` in the search: fewer rows; type `zebra`: "No Matching Conversations". Empty the search and press All.
4. Open "Fix the login page 4": the two turns as bubbles, "Preview shortened…", the note that it's already in Hermes, and Open in Hermes in place of Import. Press it: that chat opens.
5. Settings › Import Sessions again, open the sixth row (no title, so it reads "Claude Code") and press Import: it reads "Importing…", then the new chat opens, named Claude Code.
6. Run `curl -s -X POST http://127.0.0.1:9400/__fixture/foreign -d '{"error": true}'` and open Import Sessions again: "Couldn’t Find Sessions" with Try Again.
7. On your own gateway, your Claude Code and Codex conversations show, and one you import opens as a chat you can carry on in.

## O32: Files and Review (Phase 4)

The fake gateway has a small made-up folder, /home/hermes/projects/site, with two changes in it since its last commit.

1. In Settings, press Files ›. The header says Files; the folder is /home/hermes/projects/site, "The default folder on the computer running Hermes", with secret and src first, then big.log, logo.png and README.md.
2. Open src, then press ↑ Up: back where you were. Open README.md: its text, read-only, and you can select and copy it. Press ‹ Files.
3. Open big.log: an orange line says "Showing the first 512 KB of 3 MB."
4. Open logo.png: it opens in your picture viewer.
5. Open secret: "Can’t Open This Folder" in words, no error codes.
6. Press Choose Folder…: a window opens at /home/hermes/projects with site and notes. Open notes and press Use This Folder: Files shows todo.txt, "Folder you chose", and a Use Chat’s Folder button. Quit Lookout and open Files again: still notes.
7. Settings › Review: notes isn't a Git folder, so "Not a Git Folder" with Choose Folder…. Press Use Chat’s Folder: back to site, with src/app.py "+3 −1" and NEW.md "+5".
8. Open src/app.py: the diff, added lines green, removed ones red. Nothing on either page changes anything on the gateway.
9. On your own gateway, Files shows the folder of the chat you were last in (or Hermes' default), and Review its uncommitted changes.

## O33: Bot Profiles (Phase 4)

Give the fake gateway a second bot and a richer model catalog first:

```bash
curl -s -X POST http://127.0.0.1:9400/__fixture/bots -d '{"writer": {"ui_meta": {"hermes-bots": {"title": "Writer"}}}}'
curl -s -X POST http://127.0.0.1:9400/__fixture/model -d '{"options": {"writer": [{"slug": "anthropic", "name": "Anthropic", "models": ["claude-sonnet-5", "claude-haiku-4-5", "claude-opus-4-5-20251101"], "authenticated": true}]}}'
```

1. In Settings, press Bot Profiles ›. The header says Bot Profiles: Hermes first ("default · … · 3 skills"), then Writer, and "2 profiles" under them. Type "writ" in Search Profiles: only Writer.
2. Open Hermes: Bot ID, Default Model, Provider, Skills Installed and Folder, with Copy beside the folder. No Rename Bot or Delete Bot; it says "The default profile can’t be renamed or deleted."
3. Press Default Model ›: a Default Model sheet says "Applies to Hermes only, the same as Settings › Model. A chat can still switch its own model." and lists Anthropic · Sonnet 5. Cancel.
4. Back on Writer's page, press Default Model ›: the note says "Applies to Writer only. A chat can still switch its own model." and the sheet lists Anthropic's Sonnet 5, Haiku 4.5 and Opus 4.5. Press Anthropic · Haiku 4.5: the row reads "Switching…", then Haiku 4.5, and Provider stays anthropic. Go back to the list: Writer's line carries Haiku 4.5.
5. Make the next pick ask first: `curl -s -X POST http://127.0.0.1:9400/__fixture/model -d '{"confirm": true, "confirm_message": "Opus costs more per message. Use it anyway?"}'`. Open Writer's Default Model › and press Opus 4.5: "Use Opus 4.5?" with that message, Cancel and Use It. Cancel changes nothing; pick it again and press Use It: the row reads Opus 4.5.
6. Make picks fail: `curl -s -X POST http://127.0.0.1:9400/__fixture/model -d '{"confirm": false, "set_fail": {"writer": "Model set is read-only on this computer"}}'`. Pick Sonnet 5: "Couldn’t Change the Model" with the reason and Try Again, and the row stays Opus 4.5. Send `{"set_fail": {}}`, press Try Again: the row reads Sonnet 5.
7. Make the catalog fail: `curl -s -X POST http://127.0.0.1:9400/__fixture/model -d '{"fail": {"writer": "Model catalog is unavailable"}}'`. Open Default Model ›: "Couldn’t Load Models" with the reason and Try Again. Send `{"fail": {}}` and press Try Again: the list comes back.
8. Press Instructions ›: "You are Hermes, a helpful assistant." in a monospaced font, read-only. Press Edit: the way back turns into Cancel, and Save stays grey until you type. Type a word, press Cancel: "Discard Changes?" Press Keep Editing, then Save: "Saving…", then "Instructions Saved", and back to reading.
9. Press Edit, type a word and wait two seconds, then quit Lookout. Open it again and go back to Hermes' Instructions: "Restore Unsaved Changes?" Restore brings your words back.
10. While editing, change the file behind Lookout's back:

   ```bash
   curl -s -X POST http://127.0.0.1:9400/__fixture/soul-edit -d '{"profile": "default", "content": "Changed elsewhere."}'
   ```

   Press Save: "Instructions Changed on Your Gateway". Use Their Version shows "Changed elsewhere."
11. Make saves fail with `curl -s -X POST http://127.0.0.1:9400/__fixture/profiles -d '{"soul": true}'`, edit and Save: "Couldn’t Save Instructions" with the reason and Try Again, and your text stays. Send the same with `false`, press Try Again: saved.
12. Back on Writer's page, press Rename Bot…: type "Bad Name" and it turns red with Rename off; type "editor" and Rename. The page now says Bot ID editor, and the bot is still called Writer in the bots list.
13. Press Delete Bot…: "Delete “Writer”?" with "Writer’s memory, skills, settings and chats are deleted from your gateway. This can’t be undone." Delete Bot: it's gone from the list and from the bots, and if its chat was open, Hermes' takes its place.
14. On your own gateway, Bot Profiles lists your bots with their models; open a bot's Instructions to read its SOUL.md, and change nothing you want to keep.

## O34: The Update Hermes sheet (Phase 4)

Restart the fake gateway first, so it hasn't been updated yet.

1. In Settings, press Status & Maintenance ›, then Update Hermes…. A sheet opens on "Checking Fixture…", then "Update Hermes on Fixture" with 0.22.3, a line saying bots finish their replies first, What's New with three items, Update Channel: Stable, and the steps Check (ticked), Wait for Bots, Install, Restart and Confirm.
2. Change the channel to Canary: What's New now has five items. Press Not Now, then Update Hermes… again: it checks again.
3. Press Update. The steps tick off: Wait for Bots says "Finishing replies on Hermes and research · up to 32 min", then Install, Restart and Confirm. It ends on "Updated to 0.23.0" with "0.22.3 → 0.23.0". Press Done. Status & Maintenance now says Up to Date and the version 0.23.0.
4. Press Update Hermes… again: "Hermes Is Up to Date".
5. Restart the fake gateway and make it a Docker install: `curl -s -X POST http://127.0.0.1:9400/__fixture/update -d '{"can_apply": false, "method": "docker", "selectable": false}'`. Update Hermes… says "Fixture Can’t Update Itself", that Hermes runs in a Docker container here, and the command to run, with Copy Command. No channel to choose.
6. Ctrl+K, type "update": Update Hermes opens Status & Maintenance with the sheet.
7. Make the next update wait on bots: `curl -s -X POST http://127.0.0.1:9400/__fixture/update -d '{"wait_bots": 5, "bump": true}'`. Restart the fake gateway, press Update Hermes…, then Update. While "Waiting for Bots…" shows, Cancel Update is there. Press it: "Cancelling…", then "Update Cancelled" and "Nothing changed. Fixture stays on its version."; the version stays 0.22.3.
8. On your own gateway, Update Hermes… shows what your Hermes would update to and what's new, and asks before anything changes. Only press Update if you mean to.

## O35: Providers (Phase 4)

Restart the fake gateway first. It has an Anthropic key saved, a ChatGPT subscription signed in, your own endpoint Home Server, and no keys for OpenRouter or DeepSeek.

1. In Settings, press Providers ›. The header says Providers: Anthropic ("1 model · Built into Hermes · Key saved"), ChatGPT or Codex Subscription ("No models · Signed in · Pro plan", in orange) and Home Server ("2 models · Your own · 192.168.1.5:8080"), each with its switch on.
2. Turn ChatGPT or Codex Subscription off: its line says Off, and "2 on · 1 off" shows under the list. Open a chat's model menu: no ChatGPT models. Turn it back on and they return.
3. Press Rename on Anthropic, type "Claude API" and Rename: the list and the model menu say Claude API. Rename it to nothing and it's Anthropic again. Home Server has no Rename: it keeps the name it has on the gateway.
4. Press + Add Provider: DeepSeek and OpenRouter to choose from. Pick OpenRouter; the key field hides what you type, Add stays off until you type, and Get a Key opens OpenRouter's page. Type anything and Add: "Added OpenRouter", and it joins the list. Quit Lookout and look in ~/.config/lookout/settings.json: no key is in it.
5. Press Remove on OpenRouter: "Remove OpenRouter?" says its key is removed from your gateway and bots that use it stop working. Remove: it's gone. Remove the subscription (Hermes signs out of it) and Home Server (deleted) the same way.
6. Quit and open Lookout again: what you turned off and renamed is still so.
7. Make the subscription's sign-in go stale: `curl -s -X POST http://127.0.0.1:9400/__fixture/auth-health -d '{"openai-codex": {"status": "stale", "renews": false}}'`, then go back to Settings and open Providers again (do this before step 5 removes it, or restart the fake gateway first). Its row says in orange that Hermes' sign-in has expired and why, with the command `hermes auth add openai-codex`, Copy and Check Again. Check Again leaves it stale. Send the same with `{"renews": true}` and press Check Again: "ChatGPT or Codex Subscription is signed in again" and the orange line goes.
8. On your own gateway, Providers lists what your Hermes has. Remove nothing you still use.

## O36: Subagents (Phase 4)

Restart the fake gateway first. Its main bot has two model routes, fast (the default) and deep, and uses Default.

1. In Settings, press Subagents ›. The header says Subagents. Under Delegation Backend, Default is picked, and Model routes and Profile routes can be picked too. The line under them names the bot and says a change applies to new chats.
2. Pick Model routes: "Subagents use Model routes from their next chat." Model Routes shows fast (· Default, "Anthropic · Haiku 4.5") and deep ("Anthropic · Sonnet 5 · High · +1 fallback").
3. Press + Add Model Route and Save with nothing filled in: each field says what it needs, and nothing is saved. Fill in cheap, a description, ChatGPT or Codex Subscription and gpt-5.5-mini, tick No fallback and Save: "Added cheap", and it's last in the list with "No fallback".
4. Press Edit on deep: its fields are filled in and "Keeps its 1 fallback." shows. Rename it think, set Speed to Fast and Save: the row says think with Fast. Press Make Default on think: fast loses "· Default" and think gets it. Press ↑ on cheap twice: it's first.
5. Press Delete on think: "Delete think?" says it's your default route. Delete: it's gone, and no route is the default.
6. Pick Profile routes: every Hermes profile is listed with a box. Tick default, press Describe, type when to pick it and Save: the line shows it. Make Default, then untick it: it's no longer the default.
7. Unload the plugin: `curl -s -X POST http://127.0.0.1:9400/__fixture/routing -d '{"plugin": false}'`, then press Check Again. An orange note says the saved backend can't run, Model routes and Profile routes say they need the Advanced Delegation plugin, and the command to install it shows with Copy. Press Switch to Default: the note goes.
8. On your own gateway, open Subagents for a bot. Change nothing there you rely on.

## O37: Passwords (Phase 4)

Restart the fake gateway first. Its vault holds a login, My Bank, and an address, Home, and it has a Bitwarden that's on but locked. Its master password is `open sesame`.

1. In Settings, press Passwords ›. The header says Passwords. Under Logins, Cards & Addresses: Logins with My Bank ("ana@example.com · bank.example") and Addresses with Home. Password Managers lists Bitwarden in orange, "On, but locked". Keys says Provider keys "1 set" and Tool keys "None set"; Providers › opens Providers.
2. Press + Add to Vault. Leave the login fields empty and Save: "A login needs an email or username and a password." Type a website without https:// and Save: it asks for the address starting with https://. Fill in a name, https://mail.example, a username and a password, and Save: "Added … to the vault", and it's under Logins. The password field hides what you type.
3. Add a Card with a number, 04/29 and a security code: it's listed under Cards with no number shown. Quit Lookout and look in ~/.config/lookout/settings.json: no card number or password is in it.
4. Press Unlock… on Bitwarden and type a wrong password: Bitwarden refuses it and says so. Type `open sesame`: "Bitwarden is unlocked." and its line says Unlocked. Press Lock: it's locked again. Turn its switch off: "Off: bots don’t fill logins from it."
5. Press Delete on Home: "Delete Home?" says bots can't fill it any more. Delete: it's gone.
6. On your own gateway, open Passwords. Delete nothing you use.

## O38: background tasks and gateway notices (Phase 2)

Update the fake gateway to this build, then start it with a background task on its open chat and reopen Lookout:

```bash
curl -s -X POST http://127.0.0.1:9400/__fixture/process -d '{"processes": [{"session_id": "proc_1", "command": "npm test", "status": "running"}]}'
```

1. Move Lookout's window to the background, then run `curl -s -X POST http://127.0.0.1:9400/__fixture/process -d '{"processes": [{"session_id": "proc_1", "command": "npm test", "status": "exited", "exit_code": 1, "output_tail": "2 failed"}]}'` and wait a few seconds: an Omarchy notification says "Background task failed" with "npm test (exit 1)" and the last line of output.
2. Bring Lookout to the front: the background notification goes away.
3. Emit a credit notice while Lookout is in front: `curl -s -X POST http://127.0.0.1:9400/__fixture/emit -d '{"type": "notification.show", "payload": {"key": "credits.depleted", "id": "n1", "level": "warn", "text": "You’re out of credits."}}'`. The notice banner shows the text; sending the same id again changes nothing.
4. Send it again with the window in the background and a new id: an Omarchy "Credits" notification appears. Send `{"type": "notification.clear", "payload": {"key": "credits.depleted"}}` the same way: the notification goes away.
5. On your own gateway, the same checks work with a task the bot starts in the background and with Hermes' own credit notices.

## O39: Config issues (Phase 4)

Restart the fake gateway first.

1. In Settings, press Status & Maintenance ›. With nothing wrong in the fake's config, there's no Config Issues heading.
2. Give it some issues: `curl -s -X POST http://127.0.0.1:9400/__fixture/config-issues -d '{"default": [{"severity": "error", "message": "terminal.backend is not one of local, docker, ssh"}, {"severity": "warning", "message": "memory.limit is very low", "hint": "Raise it"}]}'`, then press Check Again. "Config Issues · 1 error · 1 warning" shows, the error first with a red ✕, the warning with an orange ⚠ and "Raise it" under it, then a line saying to fix them in config.yaml and restart the gateway.
3. On your own gateway, open Status & Maintenance. If Hermes found anything in your config.yaml, it's listed there.

## O40: Cron Inbox (Phase 4)

The fake gateway needs inbox deliveries and a chat to open them into. With it running:

```bash
NOW=$(date +%s)
curl -s -X POST http://127.0.0.1:9400/__fixture/chats -d '{"inbox-s1": {"profile": "default", "title": "Morning digest", "hidden": true, "started": '$((NOW-3600))', "last_active": '$((NOW-60))', "messages": [{"role": "user", "content": "Summarize mail"}, {"role": "assistant", "content": "Inbox sorted"}]}, "inbox-s2": {"profile": "default", "title": "Running digest", "hidden": true, "started": '$((NOW-100))', "last_active": '$((NOW-10))', "messages": [{"role": "assistant", "content": "Working…"}]}}'
curl -s -X POST http://127.0.0.1:9400/__fixture/inbox -d '{"items": [{"session_id": "inbox-s1", "job_id": "j1", "job_name": "Morning digest", "delivered_at": '$((NOW-120))', "preview": "Inbox sorted", "unread": true, "running": false, "profile": "default"}, {"session_id": "inbox-s2", "job_id": "j2", "job_name": "Running digest", "delivered_at": '$((NOW-30))', "preview": "Working…", "unread": false, "running": true, "profile": "default"}], "running": ["inbox-s2"]}'
```

1. Press Jobs at the top of the chats list, then Inbox beside +: the header reads Inbox, the button reads "Inbox · 1", Morning digest is bold with a dot and "2 min ago", and Running digest carries Running with "Working…" under it.
2. Press Unread: only Morning digest remains; press All to bring both back.
3. Right-click Morning digest and choose Mark Read: the dot and the count go at once. Mark Unread puts them back; Mark Read again.
4. Press Running digest: its chat opens under its job name, and the message field is read-only and says "Scheduled job is still running — you can reply here once it finishes." In another terminal run `curl -s -X POST http://127.0.0.1:9400/__fixture/inbox -d '{"finish": "inbox-s2"}'`: the composer unlocks in place, reads Message, and sends.
5. Press Jobs in the sidebar and press Inbox again, then press Morning digest: the chat opens with Inbox sorted, and it is marked read in the list.
6. On your own gateway, Inbox appears in Jobs when the gateway has Cron Inbox: jobs that deliver to Inbox file their runs there, and a running delivery opens view-only until it finishes. An older gateway hides Inbox with no error.

## O40: Signing in to a provider (Phase 4)

Restart the fake gateway first. It has three accounts Hermes isn't signed in to: Claude Pro (a browser sign-in), GitHub Copilot (signed in on the gateway's computer) and Nous Portal (a device code).

1. In Settings, press Providers ›. Under the list, Sign In to a Provider lists the three. GitHub Copilot says it signs in on your gateway's computer, with its command and Copy, and has no Sign In….
2. Press Sign In… on Nous Portal: "Sign In to Nous Portal" shows Open Sign-In Page and the code ABCD-1234 with Copy. Approve it on the fake: `curl -s -X POST http://127.0.0.1:9400/__fixture/oauth -d '{"approve": "nous"}'`. Within a few seconds the sheet closes, "Signed in to Nous Portal" shows, and it leaves the Sign In list.
3. Press Sign In… on Claude Pro. Paste `wrong` and press Finish Signing In: "That code wasn’t accepted." and the sheet stays open. Paste `good-code`: the sheet closes and Claude Pro joins the providers list.
4. Start one again and press Cancel: the sheet closes, and the fake ends that sign-in.
5. On your own gateway, sign in to a provider you use only if you mean to.

## O41: Browser beside a chat (Phase 5)

Restart the fake gateway first. Omarchy has Chromium or Google Chrome.

1. Put a reply with local dev-server addresses on screen in the fake gateway's open chat:

```bash
curl -s -X POST http://127.0.0.1:9400/__fixture/emit -d '{"type": "message.complete", "payload": {"text": "Vite is at http://localhost:5173/ and the API at http://127.0.0.1:3000/api. Docs are at https://example.com."}}'
```

Above the composer a chip reads localhost:5173 and one reads 127.0.0.1:3000/api; https://example.com is not offered.

2. Start a page to open (`python3 -m http.server 5173 --bind 127.0.0.1 &`) and press the localhost:5173 chip: a Chrome app window (no tabs or address bar) opens showing the directory listing, beside Lookout, and Lookout is unchanged. Press it again: another Chrome app window opens the same address. Stop the server with `kill %1`.

3. Press × on the localhost:5173 chip: it goes and only 127.0.0.1:3000/api remains. Emit another reply that mentions http://localhost:5173/ again: it comes back at the front. Emit five replies, `http://localhost:5001/` through `http://localhost:5005/`, one at a time: only the newest four are shown.

4. In a reply's link, click a localhost address: it opens in the same Chrome app window; click https://example.com: it opens in your browser. On your own gateway, ask a bot to start a dev server and print its URL: the address appears above the composer and opens the same way.

5. Quit and reopen Lookout, then open the same chat: the chips are still there, and any dismissed address stays dismissed. In ~/.config/lookout/settings.json, browser_previews holds the addresses per chat (no secrets).

## O42: Files, Changes and session worktrees from a chat's menu (Phase 5)

Restart the fake gateway first.

```bash
NOW=$(date +%s)
curl -s -X POST http://127.0.0.1:9400/__fixture/chats -d '{"c-site": {"title": "Site work", "cwd": "/home/hermes/projects/site", "last_active": '$((NOW-60))', "messages": [{"role": "user", "content": "Open the files"}]}, "c-nofolder": {"title": "No folder chat", "last_active": '$((NOW-120))', "messages": [{"role": "user", "content": "Hello"}]}}'
curl -s -X POST http://127.0.0.1:9400/__fixture/worktrees -d '{"session_id": "c-site", "worktrees": [{"path": "/home/hermes/projects/notes", "branch": "feat/menu", "repo": "/home/hermes/projects/site", "subagent_id": "sub-1", "goal": "Fix the menu"}]}'
```

1. In the Chats list, right-click Site work: Files and Changes are in the menu. Press Files: the header says Files, the folder is /home/hermes/projects/site with "The folder of “Site work”", and Worktrees lists feat/menu · /home/hermes/projects/site, its path, and Subagent sub-1 · Fix the menu.
2. Press the worktree row: Files shows /home/hermes/projects/notes with "Session worktree" and todo.txt. Press Use Chat’s Folder: back to site.
3. Press ‹ Back: it returns to the chat, not Settings.
4. Right-click Site work and press Changes: the header says Changes, with src/app.py "+3 −1" and NEW.md "+5"; open src/app.py and see the coloured diff. Press ‹ Back: back to the chat.
5. Right-click No folder chat and press Files: "No Folder Yet" with "This chat has no folder on your gateway yet. Its files show here once it has one." rather than the gateway's default folder. Press ‹ Back.
6. Run `curl -s -X POST http://127.0.0.1:9400/__fixture/worktrees -d '{"unsupported": true}'` and open Site work › Files again: no Worktrees section and no error. On your own gateway, a Hermes with session.worktrees lists the chat's worktrees and opens their checkouts; an older gateway hides the section with no error.

## O43: Presence (Phase 5)

Restart the fake gateway first. Its browser plugin's activity list starts empty.

1. In the open chat, run `curl -s -X POST http://127.0.0.1:9400/__fixture/emit -d '{"type": "tool.start", "session_id": "c0ffee01", "payload": {"tool_id": "t1", "name": "computer_use_click"}}'`: within a second the header shows a tinted "Using its computer", the bot's row in the sidebar shows it too, and the bar's Lookout icon turns to a display with that bot and line in its tooltip.
2. Run `curl -s -X POST http://127.0.0.1:9400/__fixture/emit -d '{"type": "message.complete", "session_id": "c0ffee01", "payload": {"text": ""}}'`: the line goes from the header, row and bar, and the row returns to its normal preview. A `computer_use` start without a finish goes back by itself after 90 seconds.
3. Put a browser in use: `curl -s -X POST http://127.0.0.1:9400/__fixture/presence -d '{"browsers": [{"id": "0123456789abcdef01234567", "profile": "default", "session_id": "s1", "url": "https://www.example.test/sign-in", "busy": 1, "active": true, "agent_at": 1}]}'`. The header and row say "Browsing example.test" and the bar shows it. Change `url` to `about:blank`: "Using its browser". Add `"ask": "Sign in to Example"`: "Needs you in its browser". Use `"control": "person"`: "You’re using its browser"; `"control": "waiting"`: "Handing you its browser…". Set `"active": false` and `"busy": 0`: the line goes.
4. Restart the fake with the plugin missing (`POST /__fixture/presence {"plugin": "missing"}` before launching Lookout): no browser line appears and no error or retry loop; screen tools still show "Using its computer". On your own gateway with the browser plugin installed and a bot browsing, the row, chat header and bar follow its list; without the plugin they stay quiet.

## O44: Shared browser (Phase 5)

Restart the fake gateway first. The fake browser add-on speaks HQ's watch protocol.

1. Seed a browser for the default bot, then open its menu in the sidebar and press Watch Browser…:

```bash
curl -s -X POST http://127.0.0.1:9400/__fixture/presence -d '{"browsers": [{"id": "0123456789abcdef01234567", "profile": "default", "session_id": "s1", "url": "https://www.example.test/sign-in", "busy": 1, "active": true, "agent_at": 1}]}'
```

The pane opens headed Watch Browser, says Watching, lists Example Sign In and Docs, and shows the address. Send a frame with `curl -s -X POST http://127.0.0.1:9400/__fixture/browser-watch -d '{"frame": true}'`: a small red picture appears in the stage. Press Docs: the address changes to `https://example.test/docs`. Press ‹ Back to close the pane.

2. Open Watch Browser… again and press Take Control: the line says "You’re using its browser" and a type box appears. Type a message and press Enter; click and scroll in the stage; use ‹, ›, ⟳ and the address box. Check with `curl -s -X POST http://127.0.0.1:9400/__fixture/browser-watch`: the calls include `take`, `text`, `tap`/`down`/`up`/`move`, `scroll`, `nav` and `go` with the epoch from the new control block. Press Give Back: the line returns to Watching and the calls include `give`. Closing the pane while holding control also gives it back.

3. Put the browser in a waiting or someone-else state with `curl -s -X POST http://127.0.0.1:9400/__fixture/browser-watch -d '{"control": {"state": "waiting", "mine": true, "epoch": 3}}'` and `{"control": {"state": "person", "mine": false, "epoch": 4}}`, and add `"ask": "Sign in to Example"`: the status line shows each in turn, and typing waits until control is yours. An ask line in the status is highlighted.

4. Restart the fake with the plugin missing (`POST /__fixture/presence {"plugin": "missing"}`) and open Watch Browser…: the pane says "Needs the Browser Add-on", with no spinner or retry loop. With the plugin but no browser row for that bot, it says "No Browser Open" without dialling. On your own gateway with HQ's browser add-on and a bot browsing, its live browser appears and takes pointer, wheel and keyboard input the same way.

## O45: Your own endpoint (Phase 4)

Restart the fake gateway first. It has one endpoint of your own, Home Server.

1. In Settings, press Providers ›. Home Server has Edit and Make Default; the built-in providers have neither.
2. Press Edit on Home Server: "Edit Home Server" shows its address and llama-3 as the default model. Press Test Connection: "Connected. 2 models found." in green, and qwen-2.5 and llama-3.3 join the model menu.
3. Change the address to `192.168.1.5` and press Save: "Enter the whole address, starting with http:// or https://." and the sheet stays open. Put the address back and press Save: the sheet closes and "Saved Home Server" shows.
4. Press Make Default: Home Server's line ends with "· Default" and Make Default goes.
5. Press + Add Your Own. Name it Lab, give the address `http://unreachable.example` and press Test Connection: "Nothing answered at that address." in red. Change it to `http://lab.example:8000` and test again: the address becomes `http://lab.example:8000/v1` and qwen-2.5 is filled in as the model. Type any key and 32000 for the context window, then press Save: Lab joins the list, and its key field is empty when you open it again, with "Saved. Type a new one to replace it."
6. On your own gateway, add an endpoint only if you mean to.

## O45: Terminal (Phase 5)

Restart the fake gateway first. It serves the add-on status and the terminal socket.

1. Open Settings and press Terminal (or a bot's menu and Terminal…). The card asks "Open a Terminal on Fixture?"; press Not Now: it says "Terminal Is Off" with Turn On. Press Turn On: the card says "Opening a shell…" then the dark terminal appears with a tab "1 zsh" and "zsh" in the footer. Send a line with `curl -s -X POST http://127.0.0.1:9400/__fixture/terminal -d '{"output": "$ "}'`: it draws in the terminal. Click the screen, type a word and Enter: the fake echoes what you typed; `curl -s -X POST http://127.0.0.1:9400/__fixture/terminal` lists `input` calls with the bytes.

2. Press New Tab: a tab strip appears with "1 zsh" and "2 zsh"; click the first. Right-click a tab for Rename…, Move Left, Move Right and Close Tab; press ✕ on the front tab: "Close This Tab?" asks before its shell ends. Press End Shell: the card says "Shell Ended" and "You ended this shell."; New Shell starts another shell with a fresh session id, and exit 3 through `curl -s -X POST http://127.0.0.1:9400/__fixture/terminal -d '{"exit": 3}'` says "It exited with code 3.".

3. Copy and paste: click Copy All and paste into another app: it has the screen and scrollback. Set the clipboard to two lines and press Paste: "Paste 2 Lines?" asks first, and Paste sends them with Return between; send `curl -s -X POST http://127.0.0.1:9400/__fixture/terminal -d '{"output": "\u001b[?2004h"}'` and paste two lines again: it no longer asks and the calls show the bracketed-paste markers. Select Text… opens a page of plain text that can be selected and copied. An OSC 52 copy from the shell (`printf '\033]52;c;%s\007' "$(printf copied | base64)"`) replaces the clipboard and shows "Copied by the Shell".

4. Leave with ‹ Settings and come back: the shell reconnects with `since` and anything printed meanwhile (`{"output": "later\r\n"}`) appears once. Quit and reopen Lookout: the tabs, their names and the selected tab come back, turned on. Scroll the terminal with the wheel to see scrollback.

5. Add-on and close cards: set `{"addon": "missing"}` and open Terminal: "Update the Add-on"; set `{"addon": "outdated"}` and press Try Again: the same; set `{"addon": "ready", "supported": false}` and reopen Terminal: "No Terminal Here"; set `{"supported": true, "off": true}` and reopen: "Turned Off on Fixture"; set `{"off": false, "blocked": true}` and reopen: "Terminal Blocked on the Way"; set `{"blocked": false, "full": true}` and press Try Again: "Too Many Shells Open". With a shell open, `{"close": 4409}` says "Open in Another Window" with Open Here, and `{"close": 4403}` says "Turned Off on Fixture". On your own gateway with Hermes HQ add-on 0.9.25 or later, a real shell types, resizes and survives leaving the page for 15 minutes.

## O46: Tasks and Goals (Phase 4)

Restart the fake gateway first, then give it a few tasks and a goal:

```bash
YESTERDAY=$(date -d yesterday +%F)
curl -s -X POST http://127.0.0.1:9400/__fixture/tasks -d '{"tasks": [{"id": "t1", "title": "Pay the plumber", "due": "'$YESTERDAY'"}, {"id": "t2", "title": "Draft budget", "section": "work"}, {"id": "t3", "title": "Mockups", "goal": "g1", "milestone": "m1"}], "goals": [{"id": "g1", "title": "New site", "color": "green", "due": "2027-06-30", "milestones": [{"id": "m1", "title": "Design"}, {"id": "m2", "title": "Build"}]}]}'
```

1. Tasks shows in the chats list under Jobs. Press it: the header reads Tasks, the pills read Goals 1, Today 1, Upcoming, Inbox 2, Work 1 and Home. Today shows Overdue with Pay the plumber and "Yesterday" in red, then Next in Work with Draft budget.
2. Type `Water plants` in New task for today and press Enter: it shows under Today. Tick it: it moves to "Done today · 1".
3. Press Pay the plumber's name: its sheet shows its due day. Press Tomorrow, pick High in Priority and press Done: it moves to Upcoming, with "!!" before its name.
4. Press its ⋯ and Delete Task: "Deleted “Pay the plumber”" shows with Undo for a few seconds. Press Undo: it comes back.
5. Press Goals: New site has a green bar, "0 of 2 milestones · by Jun 30" and its pace. Press it: its page shows "By Wed, Jun 30" and the days left, Design with Mockups under it, and Build.
6. Tick Mockups: "That was the last task in Design. Mark it done?" shows. Press Not Yet: it goes. Untick and tick Mockups again: it stays gone. Tick Design yourself, then type `Pages` under Build, tick it, and press Mark Done: "Every milestone is done. Mark this goal achieved?" shows. Press Mark Achieved: the page says "Achieved" and today's date, and ‹ Goals shows it under Achieved.
7. Press + New Goal, name it `Beta testers`, give it From 0, To 1000 and Unit testers, and press Add Goal: its page opens with "0 of 1,000 testers". Type 250 in New number and press Enter: the bar moves to 25%. Choose ⋯ › Pause: it moves to Someday. Choose ⋯ › Delete Goal… and Delete Goal: it goes.
8. Stop the fake's add-on with `curl -s -X POST http://127.0.0.1:9400/__fixture/tasks -d '{"installed": false}'` and restart Lookout: the Tasks place is gone. On your own gateway with HQ's push add-on, your tasks and goals show as HQ shows them.


## O47: Tiles (Phase 4)

Restart the fake gateway first, then give it a page and a picture, and a chat that names both:

```bash
PAGE=$(printf '<html><head><title>Revenue Week</title><meta name="hq-tile-refresh" content="30"></head><body style="background:#2a6;color:#fff;font:40px sans-serif">$%%s</body></html>' $RANDOM | base64 -w0)
PNG=iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8DwHwAFBQIAX8jx0gAAAABJRU5ErkJggg==
curl -s -X POST http://127.0.0.1:9400/__fixture/files -d '{"seed": {"/home/u/revenue.html": "'$PAGE'", "/home/u/chart.png": "'$PNG'"}}'
NOW=$(date +%s)
curl -s -X POST http://127.0.0.1:9400/__fixture/chats -d '{"tiles-s1": {"profile": "default", "title": "Numbers", "started": '$((NOW-600))', "last_active": '$((NOW-60))', "messages": [{"role": "user", "content": "Make the dashboard"}, {"role": "assistant", "content": "Done: /home/u/revenue.html and /home/u/chart.png"}]}}'
```

1. Tiles shows in the chats list. Press it: "No Tiles Yet" and how a tile is made.
2. Press Artifacts, right-click revenue.html and choose Pin as Tile: "Pinned Revenue to Tiles" shows. Pin chart.png the same way. Right-click revenue.html again: it reads Unpin Tile.
3. Press Tiles: Main 2, with Revenue Week as a picture of the green page (with Chrome or Chromium installed), its ↻ mark, and the chart.
4. Press Revenue Week: it opens in your browser. Choose ⋯ › Size › Medium: it takes two columns and draws again.
5. Press + New Page, name it Work, then on Main choose ⋯ › Move to Page › Work on the chart: Work 1. Right-click Work and Delete Page…: the chart comes back to Main.
6. Quit and start Lookout: the tiles and their names are as you left them. Switch to another gateway: its own Tiles show. On your own gateway, pin a page a bot keeps up to date: it draws again while Tiles shows, as often as its page asks.

## O48: Synced pins and settings (Phase 4)

With HQ on a Mac or phone signed in to the same gateway (or a second Lookout on another computer):

1. In HQ, pin an artifact to Tiles. Within a minute it shows in Lookout's Tiles, in the same size and page.
2. In Lookout, pin another and rename it. HQ shows both, with your name, after its next look.
3. Unpin a tile in HQ: it goes from Lookout too. Unpin one in Lookout while HQ is closed, then open HQ: it stays gone.
4. In Lookout's Settings › Providers, turn a provider off and rename another. HQ's Providers shows the same. HQ's own model names and hidden models are still there.
5. Remove a file in Lookout's Artifacts: it is gone from HQ's Artifacts too.
6. Star a model in Lookout. HQ shows it under Favorites within a minute; star another on HQ and Lookout shows it too. Unstar one on each side: both lose it, and neither star comes back.

## O49: Bot Screen (Phase 5)

On a gateway whose bot has a desktop (Linux with Xvnc, or a Mac with Hermes HQ Screen set up). Without one, step 5 is what you'll see.

1. Right-click a bot: the menu reads View Screen… the first time. Choose it: "Connecting to the screen…", then the bot's whole screen, fitted to the pane, with its size beside the title.
2. Press Take Control: "You are in control". Move the pointer, click, scroll and type on the picture: each lands on the screen where you did it, Ctrl+C included. Copy text in Omarchy and press Paste: it is typed there (on a Mac, pasted).
3. Press Give Back: the bot is in control again, and nothing you do reaches it. Right-click the bot again: it reads Watch Screen….
4. Take Control, then quit Lookout with the screen open. Start it and open the Screen: "You were in control" in orange, with Resume Control and Give Back. Give Back hands it to the bot.
5. On a gateway without a live screen: the heading says why, and the bot's latest screenshot shows with what it did and how long ago. Ask the bot to take a screenshot: the new one replaces it within a few seconds.
6. Minimise Lookout for ten seconds and bring it back: the picture comes back by itself, and you're still in control if you were.
7. Where the Mac needs setup (the screenshot fallback with "Screen sharing needs attention"): the card reads "Set Up Viewing and Control" with its three points. Press Check Setup: it shows the readiness line and remembers which health route answered. Press Set up with Hermes: the Screen closes, the bot's chat opens, the installer `hermes-hq-screen-setup.zip` is attached and the setup prompt is queued; reopen the Screen and the button reads Continue with Hermes. On a live Mac where control needs permission, Enable Screen Control opens the control-only sheet.

## O50: Voice memos (Phase 6)

With a microphone, and speech to text on at your gateway (Settings › Voice in Hermes):

1. With the message field empty, the 🎙 shows beside Send. Hold it with the mouse: within a moment the red dot and the time start, with "Slide to cancel". Say a sentence, then let go: the memo appears as your bubble, "Transcribing…" turns into what you said, and the bot answers it.
2. Press ▶ on the memo: you hear it. Press the speed until it reads 2×, play again: it's faster, and stays 2× after a restart. Click halfway along its bars: it plays from there.
3. Press the mic briefly: it keeps recording hands-free, with Delete, the time, a moving wave and Stop. Press Stop, play it back in review, then Send.
4. Hold the mic and drag left past "Release to Cancel", then let go: nothing is sent.
5. Hold the mic and drag up: it locks. Let go, record for over ten seconds, press Delete: it asks first.
6. Unplug the gateway's network (or stop Hermes) and send a memo: it doesn't go, and waits above the field as "Voice Memo 0:04". Bring the gateway back and press Send: it goes.

## O51: Read Replies Aloud (Phase 6)

With mpv installed and Text to Speech working on your gateway:

1. Right-click the 🎙 beside Send: a menu titled "Voice with <bot>" opens. Tick Read Replies Aloud.
2. Send a message: when the reply finishes, it's read out, with "Reading aloud" and Stop above the field. Older replies aren't read.
3. Switch to another chat and back: nothing is read. Untick it in a chat's right-click menu in the sidebar: the next reply stays quiet.
4. With it on, record a hands-free voice memo while a reply runs: the reply is read once you send or delete the memo.

## O52: Dictate with Hermes (Phase 6)

With a microphone, and speech to text on at your gateway:

1. Type "Note:" in the message field, then press Ctrl+Shift+S. The field turns into "Dictating 0:00" with moving bars, and Send shows a ✓.
2. Say a sentence, then press ✓ (or Done, or Ctrl+Shift+S again): "Transcribing" shows briefly, then your words appear after "Note:" with a space. Nothing is sent to the bot.
3. Start again and press Esc: nothing is typed.
4. Right-click the 🎙 (empty field): Dictate with Hermes is in the menu. With speech to text off at your gateway, it's greyed out and says so.

## O53: Talk with a bot (Phase 6)

With a microphone (headphones work best), and speech to text and text to speech on at your gateway:

1. In a chat with nothing typed, the button beside the field reads Talk. Click it: the field turns into a bar with "Listening", moving bars, "Hermes · 0:01", 🔊, 🎙, ↑ and End.
2. Say "what time is it" and pause: "Transcribing…", then your words appear as your message, "Thinking…", then "Hermes is speaking" while the reply is read out, then "Listening" again.
3. While it speaks, start talking: it stops at once and listens. Or click ✋.
4. Click 🎙: "Muted", and nothing you say is sent. Click it again to talk.
5. Say "stop": the bar goes, and "Voice chat ended · m:ss" shows for a moment.
6. Start again and stay quiet for two minutes: a "Voice Paused" card takes its place, with Resume and Done.

## O54: Settings › Voice (Phase 6)

1. Open Settings › Voice (or right-click the 🎙 › Voice Settings…). Three groups show: Voice Conversation, Speech to Text and Text to Speech, with your gateway's providers.
2. Change the Text to Speech provider: its own voice and model rows replace the old ones. Run `hermes config show` (or look in your config file) on the gateway: the change is there.
3. Turn Speech to Text off, go back to a chat and right-click the 🎙: Dictate with Hermes is greyed out. Turn it back on.

## O55: Live Words from Hermes (Phase 6)

With a cloud Speech to Text provider (OpenAI, Groq, ElevenLabs…) at your gateway:

1. In Settings › Voice › Speech to Text, turn on Live Transcription. Words as You Speak, under Voice Conversation, is on.
2. Press Ctrl+Shift+S and talk: your words appear above the dictation row as you say them. Press ✓: they're typed in the field.
3. Record a hands-free voice memo: the words show above the recorder. Send it: the memo's transcript is what was shown, and the bot answers it.
4. Turn Live Transcription off and dictate again: no words show while you talk, and they're typed after you stop, as before.

## O56: Grok Live (Phase 6)

With HQ's push add-on 0.9.26 or later on your bot's Hermes, and an xAI login (SuperGrok or X Premium+) or an xAI API key on that computer. Try it once with headphones and once on the speakers.

1. In Settings › Voice, set Voice Model to Grok Live. The note under it says Grok's voice holds the conversation and your voice goes to xAI. If it says Grok Live isn't available, send back the reason it gives.
2. Click Talk. The bar says Starting…, then Listening. Ask something the bot has to look up, such as "what's on my calendar today?". Your words show in the chat as your message, the bar says Thinking…, and when the bot's reply lands, Grok says it in its own voice.
3. Talk over Grok while it speaks: it stops at once and listens. On the speakers, let Grok finish a long answer without talking: it shouldn't cut itself off, which would mean it heard its own voice.
4. Click Mute and talk: nothing happens. Click Mute again and ask something else: it answers.
5. Say "stop" on its own: the conversation ends, and the bar says Voice chat ended with its length. A moment later the chat shows one Voice Chat line with the same length, and your spoken request and its reply above it fold into that line. Click it: it opens on what you and Grok said. The bot's answer to it shows nothing.
6. On the computer running Hermes, sign out of xAI (or remove the key), then click Talk again: a line says Grok Live isn't available and why, and Talk runs with the standard voice.

## O57: GPT-Live (Phase 6)

With a Hermes gateway that has GPT-Live (an OpenAI key on it; HQ's spec names Hermes v0.22.5 or later). Try it on the speakers too. GPT-Live costs about $0.05 a minute on that key while a conversation is open.

1. In Settings › Voice, set Voice Model to GPT-Live. The note says your voice goes to OpenAI. If it says GPT-Live isn't available, send back the reason it gives.
2. Click Talk. The bar says Starting…, then Listening. Ask something the bot has to look up. Your words show in the chat as your message, the bar says Thinking…, and when the reply lands the voice says it.
3. Talk over the voice while it speaks: it stops and listens. Click Mute, talk: nothing happens. Click Mute again.
4. Click End. A moment later the chat shows a Voice Chat line with the conversation's length, which opens on what was said.
5. Set Voice Model back to Standard and click Talk: the standard voice runs, with no line about GPT-Live.

## O58: Tidy words and Word Fixes (Phase 6)

1. Press Ctrl+Shift+S and say "um, open the, uh, test flight page". The field gets "Open the TestFlight page."
2. In Settings › Voice, under Word Fixes, click Add Word Fix…, type a word your gateway keeps getting wrong under Heard as and how it should read under Write it as, and Save. Dictate a sentence with that word: it's written your way.
3. Click Remove beside the fix: it's gone, and the count reads 0.

## O59: Speech model on this computer (Phase 6)

1. In Settings › Voice, with Words as You Speak on and Words From set to This Computer, click Download beside Speech Model. The percent climbs, then it reads "Getting ready…" and "Parakeet, English". It's about 530 MB.
2. Press Ctrl+Shift+S and say a sentence with a hard word in it. The words appear as you speak, and the field gets them when you stop.
3. Record a voice memo of 20 seconds or more. Its words keep up, and the memo's transcript matches what you said.
4. Set Words From to Hermes and dictate again: your gateway writes the words, as before.
5. Back on This Computer, click Remove: the model is gone, and the gateway hears your words.

## O60: Shopping cards (Phase 7)

Needs the Hermes HQ add-on (hermes-hq-push) 0.9.98 or later on the gateway.

1. Connect to the gateway once, then ask a bot "find me waterproof trail shoes under $150". Its reply carries product cards with photos, prices and stores.
2. Click a card: its page opens with Why It Fits, Where to Buy and Buy. Click Where to Buy's first store: it opens in your browser.
3. Click Notify Me of a Price Drop. Your message shows as "Notify me of a price drop: …", and the page reads Watching when you open it again.
4. Only if you mean to buy something: click Buy. The bot takes it to the last step of checkout and shows an order card with the real total. Cancel sends "Cancel order", and the card says nothing was charged.

## O61: Travel cards (Phase 7)

Needs the Hermes HQ add-on with travel cards on the gateway.

1. Ask a bot for flights between two cities on a date. Its reply shows rows with times, airline, stops and fares under the trip.
2. Click a row: its details show the bag and change rules, Book and Watch Price. Click Watch Price: your message shows as "Watch price: …", and the row reads Watching the price.
3. Ask for hotels there. Click a tile: the hotel's terms, Book and Watch Price show. Only if you mean to book: Book asks the bot to stop before paying and confirm the total.

## O62: Draft cards (Phase 7)

1. Ask a bot to draft a short Slack message or email to someone. The reply shows a draft card with To, Subject and the words.
2. Click Edit, change a word and click Send. The card reads "Sent to the bot to send, with your edits", and the bot sends that text with its own tool.
3. Ask for another draft and click Don't Send: the card reads Not sent, and nothing goes out.

## O63: Ask cards (Phase 7)

1. Have a bot that reads your messages ask before it answers one for you. The reply shows an ask card with who wrote, their words, the question and a button per choice.
2. Click a choice without a ready reply: the card reads "You answered: …", and the bot goes on.
3. When a choice has a ready reply, click it, check the reply, and click Send: the card reads "Reply approved".

## O64: Scheduled runs in the chat (Phase 7)

1. Open a chat that a scheduled job writes into. Each run reads as one line with a clock, such as "Inbox watch: 1 new inbound email", with no bracketed wrapper.
2. Click the line: the whole report opens under it.
3. A job that asks you questions shows them as the bot's own message.

## O65: Briefs (Phase 7)

1. Click Briefs in the sidebar. Each scheduled job that has run shows with its latest reports, newest first.
2. After a job runs again, click Refresh: the job shows a count, and the new report has a coloured edge.
3. Click Open Chat on a report: its run opens as a chat, and the count goes down.

## O66: Coding chats (Phase 7)

1. On a gateway with the push add-on, open a project whose chats opened pull requests. Each such chat's row shows "#N" with ✓, ✗ or … for its checks.
2. Above the project's chats, the counts read Needs You, Ready for Review, Active and Done.
3. Choose Sort › By Status in the project's menu: the chats sit under those headings, Needs You first.

## O67: Type to Chat (Phase 7)

1. Click a chat in the sidebar, then type a word without clicking the message box. The word lands in the box.
2. Press the arrow keys after clicking a chat: they still move through the list.
3. Open Jobs and type: nothing lands in the chat's box.

## O68: Device Access from this computer (Phase 7)

1. Open Settings › Device Access on a gateway with the HQ add-on. Every switch is off.
2. Turn on What's Playing and Play & Pause, play something in a music player, and ask a bot what's playing, then to pause it.
3. Turn on Set Alarms & Timers and ask a bot for a one-minute timer: a notification comes when it ends.
4. Turn on Email Drafts and ask a bot to write an email: a notification says it wrote one, and Open in Mail in Settings opens it in your mail app.

## O69: The Bots list's own orders (Phase 7)

1. Pin two bots. Right-click the first tile and choose Move Later: the two tiles swap.
2. Right-click any bot and choose Sort Bots By › Manual. Right-click a row and choose Move Up: it moves up one place and stays there when that bot next replies.
3. Quit and reopen Lookout: the tiles and rows are in the same order. If HQ is signed in to the same gateway on a phone or another computer, its Bots list shows the same order within a minute.

## O70: Chat colours (Phase 7)

1. Right-click a chat in the list and choose Color › Teal: a teal stripe shows before its title.
2. Quit and reopen Lookout: the stripe is still there. With HQ signed in to the same gateway elsewhere, the chat shows teal there within a minute.
3. Choose Color › No Color: the stripe goes.

## O71: Chats in your own order (Phase 7)

1. Right-click a chat and choose Sort Chats By › Manual. Right-click the second chat of a day and choose Move Up: it moves above the first and stays there when the other chat gets a new message.
2. Quit and reopen Lookout: the order is the same. With HQ signed in to the same gateway elsewhere, its list shows Sort By Manual in the same order within a minute.
3. Choose Sort Chats By › Recent Activity: the newest chat is on top again.

## O72: The prompt library (Phase 7)

1. Type something in the message box, open the model menu and choose Prompts: Save Current Message keeps it.
2. Clear the box, open Prompts and press the prompt: its words go in the message box and nothing is sent.
3. Right-click one of your own messages and choose Save as Prompt. Right-click a prompt in Prompts and choose Delete, then Undo: it comes back where it was.
4. With HQ signed in to the same gateway elsewhere, its ⋯ › Prompts shows the same prompts within a minute.

## O73: Spreadsheet files as a grid (Phase 7)

1. Ask a bot to write a small CSV file, then open it from Artifacts or Files: it shows as a grid with lettered columns and numbered rows, amounts on the right.
2. Click a heading: the rows sort by it; click again for the other way. Type in Filter: only matching rows stay.
3. Click a cell: its name (like C3) and its whole text show above, with Copy.
4. Open an Excel workbook (.xlsx) the same way: it opens in the grid, not in another app. A workbook with more than one sheet has a tab for each; dates, money and percentages show as in a spreadsheet app, and a date column sorts by date.

## O74: GBrain (Phase 7)

Needs a Hermes host with HQ's GBrain add-on (hermes-hq-gbrain). Without it, step 1 says to set GBrain up and nothing else happens.

1. Click GBrain in the sidebar (it shows when the bot has GBrain; or Ctrl+K, "GBrain"): recent pages list with their count; the chat and its draft stay as they were.
2. Type a word in Search GBrain and press Enter: only matching pages stay. Click one: it reads whole, with Links, Linked From and History; links open in place, Back returns.
3. Right-click one of your replies, Save to GBrain…: the words show to review; Save keeps it Private unless you tick Share. It then shows under Facts.
4. Under Facts, right-click it and correct its words: the new words show, still Private.
5. Turn Recall by Itself on, then Refresh: it stays on.
6. In a chat, the attach menu's Ask GBrain…: type a question, Find Sources lists Shared facts and pages (none of your Private facts); Add to Draft puts the question in the message box without sending. When the reply links a GBrain page, clicking the link opens it, and Back returns to the chat.

## O75: Run Bots on this computer (Phase 7)

Needs a model: Ollama running on this computer (`ollama serve`, with a model pulled), or an API key.

1. Settings, under Gateways: Run Bots on this computer. Lookout switches to the gateway This computer and opens Bots on This Computer.
2. Pick Ollama on this computer and the model you pulled (or a provider and paste its key), then Save.
3. Send a message: the reply streams in. Stop ends it partway, and what it said stays.
4. Quit Lookout and open it again: it starts the Bots again by itself and the chat is still there.
5. Settings: Bots on this computer… shows the model; a saved key is never shown again.
6. With a model that uses tools (most do), ask: "make a file called hello.txt saying hi". An approval card asks first; after Allow, ~/Lookout/Bots/default/hello.txt holds it. Ask it to run `ls`: Deny, and it says it didn't.
7. If Claude Code is installed and signed in: Settings: Bots on this computer…, pick Claude Code on this computer and Save. Ask it to make hello2.txt: an approval card shows the file's path; after Allow, the file is in ~/Lookout/Bots/default. Ask "what does hello2.txt say?": it reads it with no card. Its chat doesn't show in Claude Code's own list of recent sessions as one you started by hand; that's fine either way, tell me which.
8. If Codex is installed and signed in: pick Codex on this computer and Save. Ask it to run `ls`: a card shows the command; Allow, and it answers with the files. It knows what was said earlier in the chat.
9. `ls ~/.local/share/lookout/host/` shows no `token` or `keys.json`. `secret-tool search application lookout gateway "lookout-host key default"` shows the key you saved in step 2 (if you saved one). If you ran an earlier Lookout, its two files are gone after this first start.
10. Ask the Bot to run `ls` again. The card has Approve once, Allow for This Chat, Always Allow… and Deny. Press Always Allow…: a dialog asks "Always Allow This Command?" and names the command. Press Always Allow. Ask for `ls` once more, in a new chat too: it runs with no card. Settings: Bots on this computer… lists it under Always allowed; press Remove, and the next `ls` asks again.
11. Open Jobs from the rail with This computer as the gateway. Press New Job: prompt "Say hello", Every 15 minutes (or Custom, `every 5m`). Save: the job shows, Scheduled, with its next time. Press Run Now: it runs, and its run history shows a run whose chat says hello. Pause it: no next time. Resume: the next time is back. Edit the schedule to `0 9 * * *`: it says 9:00 AM. Delete it.
12. Run `lookout setup`: it offers "Start Bots on this computer now and at every login" (lookout-host.service). Say yes, make a job that runs every 5 minutes, close Lookout and run `systemctl --user stop lookout`, and wait: after it's due, open Lookout, and Jobs shows a run made while it was closed. `lookout teardown` offers to stop it again.
13. With This computer as the gateway, press + › New Bot: name it `scout`, title Researcher. It shows in the bots list and opens its chat; say hello and it answers, with the same model as your first Bot. `ls ~/Lookout/Bots` shows a `scout` folder. Pin it and hide it from its menu: both work. Settings › Bot Profiles lists both Bots; open scout › SOUL.md, add "Always answer in one sentence.", save, and ask it something long: it answers in one sentence. Rename it to `scout2`: its chats stay with it. Delete it: it goes, and `~/Lookout/Bots/scout2` stays with its files.
14. Tell the Bot "remember that I like short answers". It answers with no card. Start a new chat and ask what it knows about you: it says you like short answers. Settings: Bots on this computer… shows the note under Notes; change it to "I live in Boise", press Save Notes, and ask again in a new chat. Then make `~/Lookout/Skills/haiku/SKILL.md` with the lines `---`, `name: haiku`, `description: Answers in a haiku`, `---` and "Write three lines of 5, 7 and 5 syllables." Ask the Bot for a poem about snow: it reads the skill (a Use skill step) and answers in a haiku. Capabilities › Skills lists haiku.
15. Settings: Bots on this computer…, under Spending: the Bot's model is listed with what it has cost. Type 3 and 15 as its prices in and out, press Save, and chat once: the line says what that reply cost. Type 0.01 as the daily limit for this Bot and press Save Limits, then chat twice: the second answer is "This Bot reached its daily spending limit." Clear the limit and press Save Limits: the Bot answers again. Usage under Settings shows the same tokens by day and by model.
16. Tell the Bot "I need to renew my passport": it offers to add a task. Say yes: Tasks › Inbox shows "Renew passport" (or its words for it). Add "Call mom" on Tasks yourself, then ask the Bot to mark Call mom done: it says that task is yours to change, and Tasks still shows it open. Ask it to put a task of its own on the list, do it, and mark it ready: Tasks shows it ready with its note.
17. Ask the Bot for a tile with today's date in big letters: it answers with the tile, no card. Pin it from the reply: Tiles shows it. Open Files: the Bot's folder lists `.lookout`, and nothing outside `~/Lookout/Bots` can be opened there.
18. Bots on this computer…, under Backup: type a password of 12 characters or more and press Back Up…; save it in your home folder. `grep -c` a word from one of your chats in the file: 0. Then move `~/.local/share/lookout/host` and `~/Lookout/Bots` aside, start Lookout again, Run Bots on this computer, type the password, press Restore… and pick the file: your Bots, chats and notes come back, and the sheet says to add their keys again. Restore the same file once more: it says this computer already keeps Bots. Press Erase Everything…, leave the box unticked, Erase: the Bots are gone, their folders stay in `~/Lookout/Bots`.
19. Ask the Bot to keep what it just did as a skill: the card shows the skill's name, when to use it and all of its instructions, with Allow and Deny only. Allow: `~/Lookout/Skills/<name>/SKILL.md` holds it and Capabilities › Skills lists it.

## O76: Chat tabs (Phase 7)

Needs a bot with three or more chats besides its own.

1. Open the bot. A strip over its chat reads Bot Chat, then its other chats, then All N → and +. An unread chat has a dot.
2. Press one tab: its chat opens and its tab is marked. Press Bot Chat: back to the bot's own.
3. Ctrl+Tab goes to the next tab and round to Bot Chat; Ctrl+Shift+Tab goes back.
4. Right-click a tab you're not on: Pin Chat, Mark as Read (or Unread), Archive Chat, Remove from Tabs. Remove from Tabs takes it out of the strip; on the tab you're on it's greyed out.
5. In the Chats list, right-click that chat: Open in New Tab is first. Press it: the chat opens and its tab is back in the strip.
6. Send a message that takes a while, then press another tab while it answers. The first tab shows a green dot, then an unread dot when the reply is done.
7. All N → shows only this bot's chats on the Chats side.
8. Settings › Chats: turn off Chat tabs over each bot's chat. The strip goes; turn it back on.

## O77: Sidebar sections and chat sorting (Phase 7)

1. In the sidebar, press the Bots heading: the bots fold away; press it again and they're back. Do the same with Group chats and Chats. (The pages are on the rail now; see O78.)
2. Fold Bots and Chats, then quit Lookout and open it again: they're still folded.
3. Press ⇅ beside the Chats heading. Group By › Bot: each bot's chats under its name, pinned chats still first.
4. Group By › Status: chats waiting on you, then working, then unread, then the rest. Group By › Project and Flat List work too.
5. Group By › Recent, then Sort By › Created: the chats you started last come first, in one list. Sort By › Status and Manual work too; Updated puts the date headings back.
6. If you use HQ too, its chat list takes the same Group By and Sort By after a minute (Flat List stays on this computer).

## O78: HQ's rail (Phase 7)

1. Start Lookout on a gateway. Down the left edge is a narrow rail: a bot (Bots) at the top, lit, then a clock with an
   arrow (Chats) and a folder (Projects); under a line, Kanban (when the gateway has it), Jobs and Artifacts; a ⋯
   (More); and the gear (Settings) at the foot. Hover each icon: its name shows. The icons follow the Omarchy theme's
   colours; switch themes and they follow.
2. The panel beside the rail is titled Bots and lists the bots and group chats, the whole height. Press Chats: the
   panel is titled Chats and lists every chat, with the search and ⇅. Press Projects: the projects. Press Bots again:
   the bots are back. Ctrl+F in the chats list (or Ctrl+K › Search what was said) goes to Chats by itself.
3. Press Jobs. The Jobs page fills the window and the panel goes; Jobs is lit on the rail. Press Chats: the page
   closes and the chats list is back.
4. Press ⋯. A list of every page shows, each with a pin. Press Briefs: it opens, and ⋯ is lit. Open ⋯ again and press
   Briefs' pin: Briefs joins the rail under Artifacts.
5. Right-click Briefs on the rail: Move Up, Move Down and Unpin. Move Up: it goes above Artifacts. Quit and start
   Lookout again: the rail is as you left it. Right-click Briefs › Unpin: it leaves the rail and stays in ⋯.
6. Press the gear: Settings opens, and the panel goes. Press Bots: back to the chat.
7. Make the window narrow (under 760 px wide). The rail stays; Ctrl+B shows the panel over the chat, beside the rail.

## O79: Window tabs (Phase 7)

1. Start Lookout on a gateway with two bots and a few chats. Along the top of the chat is a strip: ‹ and ›, a tab with
   the bot's name (the chat on show, outlined), + and ▾.
2. Open one of the bot's other chats, then the second bot, then one of its chats. Each gets a tab: the bots' own chats
   first, then the other chats. Hover a chat's tab: its bot is named.
3. Press ‹: the chat before opens. Press Alt+Left: the one before that. Press › (or Alt+Right): forward again.
4. Open Jobs from the rail, then press a tab: the page closes and that chat opens.
5. Right-click a chat's tab › Pin Tab: it moves to the front, with a pin. Right-click another › Move Tab Left and Move
   Tab Right (only within its group). Press ▾: every tab, the one on show ticked; pick one and it opens.
6. Close the tab on show with its ×: the tab to its right opens (or to its left, at the end). Middle-click a tab:
   it closes. Right-click › Close Other Tabs: only it and the pinned ones stay.
7. Quit Lookout and start it again: the tabs are back as you left them. Switch to another gateway: its own tabs show.

## O80: The inspector (Phase 7)

1. With Lookout at least 900 px wide, open a chat where the bot ran a command and named a file or a link. Press the
   panel button at the right of the chat's title (or Ctrl+I): a panel opens on the right with the bot's name and four
   tabs, Activity, Library, Tool Calls and Sessions. The chat narrows beside it.
2. Activity: under In This Chat, Steps with a count and Files and Links with a count; press each and its tab opens.
   Under Bot, Jobs and Chat History; under Computer, Watch Browser, Bot Screen and Terminal. Ask the bot something long:
   In Progress shows what it's doing.
3. Library: the files (hover one for its full path) and the links (the site, with the address on hover). Press one:
   the chat scrolls to the message that named it.
4. Tool Calls: every step of the chat, newest first. Sessions: the bot's other chats; press one and it opens, and the
   list now shows the chat you came from.
5. Quit and start Lookout again: the panel is open on the same tab. Open Jobs: the panel hides, and comes back with the
   chat. Ctrl+I hides it; the × does too.

## O81: The Nous Marketplace (Phase 7)

1. Open the Marketplace on the rail (in More, if it isn't pinned), or Capabilities › Marketplace. It reads Nous
   Research's skill and plugin catalogs: Featured first, then a shelf for each category, each with See All.
2. Type "arxiv" in the search: the list narrows, with a count. Choose Plugins, then a tier, then Stars: each narrows or
   reorders it. Clear Filters brings the shelves back.
3. Open a skill: its name, who publishes it, its tier and category, and its SKILL.md under it. Install for your bot:
   Capabilities › Skills opens and installs it as any official skill.
4. Open a plugin: it says whether Nous pinned a reviewed commit. Install opens Install from Git with its repository and,
   when there is one, that commit filled in; nothing installs until you confirm there.
5. Turn off the network and press Refresh: the Marketplace keeps what it read and says it's using a copy read earlier.

## What to send back

For each check, pass or fail, and for any failure what you saw. The `hyprctl clients` lines for Lookout help with O1.

## Clean up

If Lookout is still installed, run `lookout teardown --yes` first. Then:

```bash
systemctl --user disable --now lookout
systemctl --user disable --now lookout-host
secret-tool clear application lookout gateway Fixture
secret-tool clear application lookout gateway lookout-host
secret-tool clear application lookout gateway "lookout-host key default"
rm -r ~/.config/lookout
xargs rm < build/install_manifest.txt
```

Then stop the fake gateway with Ctrl+C.

## O82: Faces in every theme (Phase 7)

Give a bot a face in HQ 2 on another computer or phone, in each theme in turn: HQ, Shapes, Matrix, Robot, Dots, Orb, Pixel and Emoji.

1. A moment after HQ saves it, the bot's head in Lookout's chats list, in the header and on the Jobs and Kanban rows is the same picture HQ shows: the same shape, colour, eyes and parts.
2. Switch Omarchy between a light and a dark theme. An HQ head's colours and eyes change with the page as HQ's do; Matrix lamps are brighter on dark, and a Robot, Dots, Orb, Pixel or Emoji head sits on its own tile either way.
3. Send a message to a bot with a Matrix or Dots face. While it replies, its eyes look up and its lamps change as HQ's do at rest with no motion.
4. An Emoji face shows its emoji (or its one or two letters) in the middle of its tile.

## O83: How tool calls show (Phase 7)

Open Settings. Under Tool calls, Show tool steps is on, Live tool calls reads One line, and Show completed tool summaries is on.

1. Ask a bot to run a command and read a file. While it works, one line above its reply names the step under way ("Running npm test"); once it answers, the line reads "Worked for … · N steps" or what it did, and pressing it lists the thinking and each step. A step opens its details.
2. Choose Rows. Each run of steps is its own quiet line between the reply's words, as before.
3. Choose Bubbles. Each run is a bubble with a line for each call ("🔍 Searching the web for …", "📖 Reading app.ts"), a command under its line as a small block of code.
4. Choose At the bottom and ask again. While it works, no line shows above the reply; the line just above the message box says "<bot> is running …" for each step. Once it answers, the one line shows above its words.
5. Choose In header and ask again. No steps show in the chat. By the bot's name, the step under way shows ("💻 npm test ›"); pressing it opens Steps, which lists each call as it comes, with Copy. Right-click the reply afterwards and choose Show Steps for the same sheet.
6. Choose One line again and turn off Show completed tool summaries. Ask again: the steps show while it works and clear when it answers. Right-click the reply and choose Show Steps to bring them back, then Hide Steps.
7. On HQ on another computer or your phone, the same Tool Call Style shows a minute later, and a change made there reaches Lookout.

## O84: Edit a bot's face (Phase 7)

1. Right-click a bot and choose Edit Face…. Its face shows large, with Shuffle face under its name, then Themes: HQ, Shapes, Matrix, Robot, Dots, Orb, Pixel and Emoji, each drawn as this bot would look in it.
2. Choose Robot. Head, Color, Visor and Shell show, each choice drawn, then Antenna and Ears. Pick the cat head, a colour and Twin; the big face follows each pick.
3. Choose Emoji and type an emoji or two letters; choose Pixel and press New creature; choose HQ and turn the accent dot on or off.
4. Press Save. The sheet closes and the bot's head in the list, the header and its rows shows the new face. In HQ on another computer or your phone, the same face shows a moment later.
5. Change the face in HQ on your phone, then without reopening the sheet in Lookout, try saving another face for the same bot. Lookout says it couldn't save the face and shows the phone's.
6. Open Edit Face… again and press Use Default. The bot goes back to the face HQ picks from its name.

## O85: What a Bot on this computer may do (Phase 7)

1. Open Settings › Gateways › Bots on This Computer for a Bot on this computer. Under What it may do, Ask first is chosen, and Auto-approve all requests is off.
2. Ask the Bot to write a file in its folder. The approval card shows. Say no.
3. Choose Work in its folder and ask again. The file is written with no card. Ask it to run `ls`: the card shows.
4. Choose Full access. Lookout asks "Give … Full access?" first; press Cancel and Work in its folder stays chosen. Choose it again and press Give Full Access. Ask it to run `ls`: it runs with no card. Ask it to save a skill: the card still shows.
5. Turn on Auto-approve all requests. Lookout asks first; press Auto-Approve. Ask it to save a skill: it's saved with no card, and shows in Capabilities.
6. Turn Auto-approve off: Full access stays chosen. Choose Ask first and ask it to run `ls`: the card shows again.
