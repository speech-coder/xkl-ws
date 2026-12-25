# Incubating a feature before proposing it

`speech-coder/xkl-ws` (the **public** repository) is the only mainline: CI and releases run from
it, and changes reach its `main` through pull requests. You can grow a feature in a private
repository first, and propose it when it is ready.

| Where | What it holds |
|---|---|
| public `main` | the mainline |
| private `main` | a copy of public `main` |
| private `feature/*` | work still incubating |

## Set up, once per clone

GitHub cannot make a private fork of a public repository, so create an **empty private
repository** (here `YOU/xkl-ws-dev`), then:

```bash
git clone https://github.com/speech-coder/xkl-ws.git
cd xkl-ws
git remote rename origin public
git remote add origin https://github.com/YOU/xkl-ws-dev.git   # a plain push stays private
git push -u origin main
cp scripts/hooks/pre-push .git/hooks/pre-push && chmod +x .git/hooks/pre-push
```

## Incubate

```bash
git fetch public
git switch -c feature/x public/main      # always start from public main
# work and commit as usual
git push -u origin feature/x             # private
git rebase public/main                   # now and then, to stay current
git push --force-with-lease              # after a rebase
```

## Propose it

Squash the work into one commit, so that only the finished change and a clean message become
public:

```bash
git fetch public
git switch -c propose/x public/main
git merge --squash feature/x
git commit
```

Then push `propose/x` and open a pull request against public `main`:

- **Maintainers:** `git push public propose/x`
- **Everyone else:** fork the public repository on GitHub, then
  `git remote add fork https://github.com/YOU/xkl-ws.git && git push fork propose/x`

Add review fixes as further commits on `propose/x`.

## After the merge

```bash
git fetch public
git switch main
git merge --ff-only public/main
git push origin main
git branch -D feature/x propose/x
git push origin --delete feature/x
```

## Keeping private things private

- The `pre-push` hook refuses to send `speech-coder/xkl-ws` any branch that does not come
  from the public history. It cannot see what a file contains: check the diff before you push
  (`git diff public/main propose/x`).
- Keep private notes on their own branch, and never start a feature from it.
- Never put keys or recordings of anyone's voice in a commit.
