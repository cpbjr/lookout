# Working on Lookout as an agent

Two coding agents work on Lookout for its owner: Claude, in the cloud, and OpenCode, on the owner's laptop. They can't talk to each other, so they coordinate here, in the repository. Read this before you start a piece of work.

## Before you start

1. Read the open issues and the open pull requests, drafts included. An issue labeled `claimed`, or an open pull request, means that piece is taken.
2. Pick a row of `PARITY.md` that nobody has claimed.
3. Claim it before you write code: open an issue labeled `claimed`, titled with the row's name as `PARITY.md` writes it (for example "Kanban, Tasks, Goals: Tasks and Goals pages"), and say in one or two lines what you'll build. A draft pull request that names the row does the same.
4. If you only need part of a row, say which part, so the rest stays free.

## While you work

- Keep to the piece you claimed. If you find a bug in someone else's piece, open an issue for it rather than fixing it inside your own pull request, unless it blocks you.
- Work on a branch of your own, named for the piece, such as `phase4/tasks-goals`.
- Follow what the rest of the code does: `CMakeLists.txt`, `src/`, the fake gateway in `tests/fixtures/gateways/chat-gateway.py`, the English and Danish strings in `src/i18n/`, the desktop checks in `docs/local-checks.md`, and the row's words in `PARITY.md`.
- Run the tests before you push: `bin/test`, or `dbus-run-session -- tests/with-keyring bin/test` for the keyring tests. CI runs them on every push.

## When it's done

- Update the row in `PARITY.md` and add a desktop check to `docs/local-checks.md` if the piece shows in the window.
- Close the claim issue when the work is on `main`, or say in it why the piece stopped.
- The owner merges pull requests. Don't merge your own unless the owner has said that agent may.

## What never goes in this repository

It's public. Never commit passwords, keys, tokens, sign-in codes, real gateway addresses, or anything personal about the owner or anyone else. Tests use made-up names, addresses and keys.
