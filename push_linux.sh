
#!/bin/bash

cd ~/Projects/BINGO || exit 1

echo
echo "================================"
echo "       BINGO - Git Push"
echo "================================"

echo
echo "Checking Git status..."
git status

echo
read -p "Enter commit message: " message

if [ -z "$message" ]; then
    echo "Commit message cannot be empty."
    exit 1
fi

echo
echo "Adding changes..."
git add -A

echo
echo "Creating commit..."
git commit -m "$message"

if [ $? -ne 0 ]; then
    echo "Commit failed or there is nothing to commit."
    exit 1
fi

echo
echo "Pushing to GitHub..."
git push origin v.2

if [ $? -ne 0 ]; then
    echo "Push failed. Check your Git status."
    pause
    exit 1
fi

echo
echo "================================"
echo "       PUSH SUCCESSFUL!"
echo "================================"
