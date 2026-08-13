#!/usr/bin/env bash
# Inspect a pdfimages-produced extract directory: image type histogram,
# size buckets, sample CCITT .params, sample text around a given page.
set -euo pipefail

if [[ $# -lt 1 ]]; then
  echo "usage: $0 <extract-dir>" >&2
  exit 2
fi

dir=$1
imgdir="$dir/images"

echo "image type counts:"
ls "$imgdir" | awk -F. '{print $NF}' | sort | uniq -c | sort -rn

echo "size buckets:"
find "$imgdir" -type f ! -name '*.log' -printf '%s\n' \
  | awk '{
      if ($1 < 1024) b++;
      else if ($1 < 10240) k++;
      else if ($1 < 102400) K++;
      else M++;
    } END { print "<1KB:"b, "1-10KB:"k, "10-100KB:"K, ">100KB:"M }'

echo "sample CCITT .params:"
first_params=$(ls "$imgdir"/*.params 2>/dev/null | head -1 || true)
if [[ -n "$first_params" ]]; then
  echo "$first_params:"
  cat "$first_params"
fi

echo "biggest images:"
find "$imgdir" -type f ! -name '*.log' ! -name '*.params' -printf '%s\t%p\n' \
  | sort -rn | head -5
