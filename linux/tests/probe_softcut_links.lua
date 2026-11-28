-- M47 (docs/port/phase-m47.md; run_all.sh): the links between crone and softcut. after start-up softcut:output_1/2 are linked to crone:input_3/4 (and crone:output_3/4 to softcut:input_1/2); a link that is taken away comes back by itself
#sleep 5
#sh jack_lsp -c > "$MARKS.start"
#sh jack_disconnect softcut:output_1 crone:input_3
#sh jack_disconnect softcut:output_2 crone:input_4
#sleep 3
#sh jack_lsp -c > "$MARKS.back"
#sh jack_disconnect crone:output_3 softcut:input_1
#sh jack_disconnect softcut:output_2 crone:input_4
#sleep 3
#sh jack_lsp -c > "$MARKS.back2"
print("PROBE softcut links done")
