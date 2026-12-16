#!/bin/sh
# Build and run the libFuzzer drivers for a few seconds each.
# Needs clang with -fsanitize=fuzzer (compiler-rt); artifacts and corpora stay under $OUT.
#   tests/fuzz/run.sh [seconds]
set -e

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${OUT:-${TMPDIR:-/tmp}/lbbs-fuzz}
SECS=${1:-60}
CLANG=${CLANG:-clang}
CC_FLAGS="-g -O1 -fsanitize=fuzzer,address,undefined -DHAVE_CONFIG_H -I$ROOT -I$ROOT/include -I$ROOT/src"

mkdir -p "$OUT/corpus_lml" "$OUT/corpus_ws" "$OUT/corpus_io" "$OUT/corpus_bwf" "$OUT/corpus_str_process"

printf '\201\202\021\042\063\104\160\100' > "$OUT/corpus_ws/ws_text_ab"
printf '\202\212\021\042\063\104\041\023\001\167\045\027\005\163\051\033' > "$OUT/corpus_ws/ws_bin_ten"
printf '\211\202\021\042\063\104\171\113' > "$OUT/corpus_ws/ws_ping_hi"
printf '\210\203\021\042\063\104\163\133\126' > "$OUT/corpus_ws/ws_close"
printf '\001\203\021\042\063\104\143\107\100\200\212\021\042\063\104\170\130\126\176\040\022\003\074\042\022' > "$OUT/corpus_ws/ws_resize"
printf '\202\002\157\153' > "$OUT/corpus_ws/ws_unmasked"
printf '\302\200\021\042\063\104' > "$OUT/corpus_ws/ws_rsv"
printf '\202\376\000\310\021\042\063\104\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120\120' > "$OUT/corpus_ws/ws_16bit"

printf '\133\165\162\154\040\150\164\164\160\072\057\057\164\145\163\164\056\145\170\141\155\160\154\145\056\143\157\155\135\143\154\151\143\153\133\057\165\162\154\135\012' > "$OUT/corpus_lml/lml_url"
printf '\072\040\161\165\157\164\145\144\040\154\151\156\145\012\072\040\072\040\144\145\145\160\145\162\012\160\154\141\151\156\012' > "$OUT/corpus_lml/lml_quote"
printf '\133\143\157\154\157\162\040\162\145\144\135\122\145\144\133\057\143\157\154\157\162\135\040\142\157\144\171\040\133\142\135\142\157\154\144\133\057\142\135\012' > "$OUT/corpus_lml/lml_color"
printf '\133\160\154\141\151\156\135\133\143\157\154\157\162\040\162\145\144\135\162\145\144\133\057\143\157\154\157\162\135\133\057\160\154\141\151\156\135\012' > "$OUT/corpus_lml/lml_plain"
printf '\133\057\165\162\154\135\040\133\151\155\141\147\145\040\170\135\040\133\057\165\163\145\162\135\012' > "$OUT/corpus_lml/lml_dangling"
printf '\133\165\162\154\040\150\164\164\160\163\072\057\057\145\170\141\155\160\154\145\056\143\157\155\057\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\141\135\160\154\141\171\133\057\165\162\154\135\012' > "$OUT/corpus_lml/lml_long_url"
printf '\141\142\012\133\165\162\154\040\150\164\164\160\072\057\057\170\012\143\144\012' > "$OUT/corpus_lml/lml_unclosed"
printf '\141\011\142\011\143\012' > "$OUT/corpus_lml/lml_tabs"
printf '\055\040\344\270\255\012' > "$OUT/corpus_lml/lml_narrow"

printf '\377\372\037\000\120\000\030\377\360' > "$OUT/corpus_io/io_naws"
printf '\377\373\037\141' > "$OUT/corpus_io/io_will_naws"
printf '\377\377\141\377\372\030\000\170\164\145\162\155\377\360\142' > "$OUT/corpus_io/io_ttype"
printf '\377\372\037\000\120\377\377' > "$OUT/corpus_io/io_sb_escaped"

printf '\142\141\144\012\167\157\162\163\145\012' > "$OUT/corpus_bwf/bwf_words"
printf '\133\141\141\140\133\012' > "$OUT/corpus_bwf/bwf_regex"

printf '\100\000\000\101\102\033\133\061\073\063\061\155\344\270\255\346\226\207\033\133\155\012' > "$OUT/corpus_str_process/sgr_utf8"
printf '\046\001\000\011\141\142\143\011\144\012\015\347\015\012' > "$OUT/corpus_str_process/tabs_controls"
printf '\002\000\001\061\062\063\064\065\066\067\070\071\060\061\062\063\064\065\066\067\070\071\060\061\062\063\064\065\066\067\070\071\060\061\062\063\064\065\066\067\070\071\060\061\062\063\064\065\066\067\070\071\060\061\062\063' > "$OUT/corpus_str_process/wide_line"
printf '\000\001\001\053\060\070\060\060\055\060\065\063\060\043\171\172' > "$OUT/corpus_str_process/tz_offsets"

$CLANG $CC_FLAGS "$ROOT/tests/fuzz/fuzz_lml.c" \
       "$ROOT/src/lml.c" "$ROOT/src/log.c" "$ROOT/src/str_process.c" "$ROOT/src/trie_dict.c" \
       -o "$OUT/fuzz_lml"
$CLANG $CC_FLAGS "$ROOT/tests/fuzz/fuzz_ws.c" \
       "$ROOT/src/ws.c" "$ROOT/src/base64.c" "$ROOT/src/log.c" \
       -o "$OUT/fuzz_ws"
$CLANG $CC_FLAGS "$ROOT/tests/fuzz/fuzz_io.c" \
       "$ROOT/src/base64.c" "$ROOT/src/common.c" "$ROOT/src/io.c" "$ROOT/src/log.c" "$ROOT/src/ws.c" \
       -lssh -o "$OUT/fuzz_io"
$CLANG $CC_FLAGS "$ROOT/tests/fuzz/fuzz_bwf.c" \
       "$ROOT/src/bwf.c" "$ROOT/src/log.c" -lpcre2-8 \
       -o "$OUT/fuzz_bwf"
$CLANG $CC_FLAGS "$ROOT/tests/fuzz/fuzz_str_process.c" \
       "$ROOT/src/str_process.c" "$ROOT/src/log.c" \
       -o "$OUT/fuzz_str_process"

"$OUT/fuzz_lml" -artifact_prefix="$OUT/" -max_total_time="$SECS" -max_len=4096 "$OUT/corpus_lml"
"$OUT/fuzz_ws" -artifact_prefix="$OUT/" -max_total_time="$SECS" -max_len=4096 "$OUT/corpus_ws"
"$OUT/fuzz_io" -artifact_prefix="$OUT/" -max_total_time="$SECS" -max_len=4096 "$OUT/corpus_io"
"$OUT/fuzz_bwf" -artifact_prefix="$OUT/" -max_total_time="$SECS" -max_len=4096 -timeout=5 "$OUT/corpus_bwf"
"$OUT/fuzz_str_process" -artifact_prefix="$OUT/" -max_total_time="$SECS" -max_len=4096 "$OUT/corpus_str_process"
