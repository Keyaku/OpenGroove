#!/bin/sh
# report.sh NAME...: `make test`'s summary of the runs tests/run_test.sh left in build/test-run: each failure with the end
# of its log, the slowest tests, the count. Exits 1 when a test failed or left no result.
fail=0
for n in "$@"; do
	r=build/test-run/$n/result
	if [ ! -f "$r" ]; then
		echo "FAIL $n: no result"
		fail=1
	elif [ "$(cut -d' ' -f1 "$r")" != ok ]; then
		echo "FAIL $n ($(cut -d' ' -f2 "$r") s), the end of build/test-run/$n/log:"
		tail -n 25 "build/test-run/$n/log" | sed 's/^/    /'
		fail=1
	fi
done
results=$(for n in "$@"; do cat "build/test-run/$n/result" 2>/dev/null; done)
echo "the slowest:"
echo "$results" | sort -k2,2 -n -r | head -n 10 | awk '{ printf "  %7.1f s  %s %s\n", $2, $3, $1 }'
echo "$results" | awk -v f="$fail" '{ n++; t += $2; if ($1 == "ok") ok++ } END { printf "%d of %d passed; %.0f s of test time (the logs: build/test-run/NAME/log)\n", ok, n, t }'
exit $fail
