#!/bin/bash
set -e
mkdir -p .ci-metrics
ccache --show-stats --verbose > .ci-metrics/ccache.txt
ccache --print-stats > .ci-metrics/ccache-stats.tsv
