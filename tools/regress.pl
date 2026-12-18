#!/usr/bin/perl
use strict;
use warnings;

my $seeds     = shift // 50;       # how many seeds per latency setting
my @lats      = (3, 8);            # memory latency ranges to test
my $min_tests = 41;                # guard: fewer tests than this means something was skipped

my ($runs, $bad) = (0, 0);

for my $lat (@lats) {
    for my $seed (1 .. $seeds) {
        my $out  = `./build/obj/sim +seed=$seed +maxlat=$lat 2>&1`;
        my $code = $? >> 8;
        $runs++;

        my ($passed, $total) = $out =~ m{(\d+)/(\d+) tests passed};
        my @fails = $out =~ m{^(\[FAIL\].*)$}mg;

        my $problem;
        $problem = "no summary line"                   unless defined $total;
        $problem = "only $total tests ran"             if defined $total && $total < $min_tests;
        $problem = "exit code $code"                   if $code != 0;
        $problem = "failing tests"                     if @fails;

        if ($problem) {
            $bad++;
            print "FAIL seed=$seed maxlat=$lat ($problem)\n";
            print "  $_\n" for @fails;
            print "  repro: ./build/obj/sim +seed=$seed +maxlat=$lat\n";
        }
    }
}

print "regression: $runs runs, $bad failed\n";
exit($bad ? 1 : 0);