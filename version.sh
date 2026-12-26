#!/bin/bash

COUNT=$(git rev-list --count HEAD 2>/dev/null || echo "0")
X=$((COUNT / 100))
Y=$(printf "%02d" $((COUNT % 100)))
Z=7
VERSION="v${X}.${Y}.${Z}"

cat > kernel/include/version.h << EOF2
#ifndef VERSION_H
#define VERSION_H
#define VERSION "$VERSION"
#endif
EOF2

echo "$VERSION"
