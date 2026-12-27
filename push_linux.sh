#!/bin/bash

set -o pipefail

EXPECTED_BRANCH="v.2"
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR" || exit 1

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
    echo "Error: Expected branch $EXPECTED_BRANCH."
    echo "Current branch: $CURRENT_BRANCH"
    exit 1
fi

echo
echo "Current branch: $CURRENT_BRANCH"
echo
echo "Checking whitespace..."

if ! git diff --check || ! git diff --cached --check; then
    echo "Error: Whitespace problems found."
    exit 1
fi

if git diff --cached --quiet; then
    echo
    echo "No staged changes found."
    echo
    echo "Stage only the files you want to commit first."
    echo "Example: git add README.md push_linux.sh"
    exit 1
fi

echo
echo "================================"
echo "       STAGED CHANGES"
echo "================================"

git status --short
echo
git diff --cached --stat

echo
echo "================================"
echo "       COMPLETE STAGED DIFF"
echo "================================"

git diff --cached

echo
echo "Review the changes carefully."
echo "Only staged changes will be committed."

read -r -p "Continue with commit? (y/N): " confirm

if [[ ! "$confirm" =~ ^[Yy]$ ]]; then
    echo "Operation cancelled."
    exit 0
fi

read -r -p "Enter commit message: " message

if [ -z "$message" ]; then
    echo "Error: Commit message cannot be empty."
    exit 1
fi

echo
read -r -p "Commit and push to origin/$EXPECTED_BRANCH? (y/N): " confirm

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
echo "Pushing to origin/$EXPECTED_BRANCH..."

if ! git push origin "$EXPECTED_BRANCH"; then
    echo "Push failed. Your commit is saved locally."
    exit 1
fi

echo
echo "================================"
echo "       PUSH SUCCESSFUL!"
echo "================================"

git log -1 --oneline
git status -sb
