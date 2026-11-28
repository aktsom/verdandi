-- M47 (docs/port/phase-m47.md; run_all.sh): the owner's case. softcut's JACK client is made 3 s AFTER the first attempt to link crone and softcut (CRONE_TEST_SOFTCUT_LATE_MS), so that the attempt fails
-- ("Client::connect(): port failed", as in the owner's norns.log) and nothing links softcut:output_1/2 to crone:input_3/4 unless something tries again
#sleep 9
#sh jack_lsp -c > "$MARKS.start"
print("PROBE softcut late done")
