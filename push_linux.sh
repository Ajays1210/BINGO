#!/bin/bash
set -o pipefail
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR" || exit 1
EXPECTED_BRANCH="v.2"
echo
echo "================================"
echo "       BINGO - Git Push"
echo "================================"
if ! git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    echo "Error: This is not a Git repository."
    exit 1
fi
CURRENT_BRANCH="$(git branch --show-current)"
if [ "$CURRENT_BRANCH" != "$EXPECTED_BRANCH" ]; then
    echo "Error: Wrong branch. Expected $EXPECTED_BRANCH, found $CURRENT_BRANCH."
    exit 1
fi
echo
echo "Current branch: $CURRENT_BRANCH"
echo
echo "Checking changes..."
if ! git diff --check; then
    echo "Error: Whitespace problems found."
    exit 1
fi
echo
echo "Staging changes..."
git add -A || exit 1
if ! git diff --cached --check; then
    echo "Error: Staged changes contain whitespace problems."
    exit 1
fi
if git diff --cached --quiet; then
    echo
    echo "No changes to commit."
    exit 0
fi
echo
echo "================================"
echo "       CHANGES TO COMMIT"
echo "================================"
git status --short
git diff --cached --stat
echo
read -r -p "Enter commit message: " message
if [ -z "$message" ]; then
    echo "Error: Commit message cannot be empty."
    exit 1
fi
echo
read -r -p "Continue with commit and push? (y/N): " confirm
if [[ ! "$confirm" =~ ^[Yy]$ ]]; then
    echo "Operation cancelled."
    exit 0
fi
echo
echo "Creating commit..."
if ! git commit -m "$message"; then
    echo "Error: Commit failed."
    exit 1
fi
echo
echo "Pushing $EXPECTED_BRANCH to origin..."
if ! git push origin "$EXPECTED_BRANCH"; then
    echo "Push failed. Your commit is saved locally."
    exit 1
fi
echo
echo "================================"
echo "       PUSH SUCCESSFUL!"
echo "================================"
echo
git log -1 --oneline
git status -sb
