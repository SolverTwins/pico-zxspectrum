cd "$(dirname "$0")/.."
if [ "$1" = zx ]; then
    g++ -O2 -g -c -o host/padmap.o zx/padmap.cpp && g++ -O2 -g -c -o host/ZxPadMap.o zx/ZxPadMap.cpp && gcc -O2 -g -Wall -Wno-parentheses -Wno-unused $HCFLAGS -DZX=1 -o host/zx host/host.c zx/*.c cpc/fdc.c core/*.c host/padmap.o host/ZxPadMap.o -lm -lstdc++ 2>&1 | grep -E "error|warning" | head -20
else
    gcc -O2 -g -Wall -Wno-parentheses -Wno-unused -o host/$1 host/host.c $1/*.c core/*.c -lm 2>&1 | grep -E "error|warning" | head -20
fi
