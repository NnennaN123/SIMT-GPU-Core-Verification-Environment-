#!/usr/bin/perl
# Turn Verilator coverage files (logs/cov_*.dat, one per test) into a short,
# readable Markdown report. No extra tools needed: the .dat format is plain text.
#
# usage: perl tools/cov_report.pl [output.md] [file.dat ...]
use strict;
use warnings;
use File::Basename qw(basename dirname);
use File::Path qw(make_path);
use POSIX qw(strftime);

my $out   = shift // 'docs/COVERAGE.md';
my @files = @ARGV ? @ARGV : sort glob('logs/cov_*.dat');
die "no coverage files found: run 'make coverage' first\n" unless @files;

# 1. Merge every per-test file by adding counts for identical coverage points.
my %count;
for my $f (@files) {
    open my $fh, '<', $f or die "$f: $!\n";
    while (<$fh>) {
        next unless /^C '(.*)' (\d+)\s*$/;
        $count{$1} += $2;
    }
    close $fh;
}

# 2. Decode each point. A point is "hit" if ANY instance of that module hit it
#    (the GPU has several cores and threads running the same code).
my %pt;
for my $key (keys %count) {
    my %h;
    for my $kv (split /\001/, $key) {
        next if $kv eq '';
        my ($k, $v) = split /\002/, $kv, 2;
        $h{$k} = $v // '';
    }
    my $file = basename($h{f} // '?');
    my $id   = join '|', $file, $h{l} // 0, $h{n} // 0, $h{t} // '?', $h{o} // '';
    $pt{$id} //= { file => $file, line => $h{l} // 0, type => $h{t} // '?',
                   note => $h{o} // '', hit => 0 };
    $pt{$id}{hit} = 1 if $count{$key} > 0;
}

my %label = (line => 'Line', branch => 'Branch', expr => 'Expression',
             fsm_state => 'FSM state', fsm_arc => 'FSM transition', toggle => 'Toggle');
my @order = qw(line branch expr fsm_state fsm_arc toggle);

# 3. Totals by type and by file.
my (%tot, %hit, %ftot, %fhit);
for my $p (values %pt) {
    $tot{$p->{type}}++;
    $hit{$p->{type}}++ if $p->{hit};
    $ftot{$p->{file}}{$p->{type}}++;
    $fhit{$p->{file}}{$p->{type}}++ if $p->{hit};
}

sub pct {
    my ($h, $t) = @_;
    return '-' unless $t;
    return sprintf('%.1f%%', 100 * ($h // 0) / $t);
}

sub ranges {
    my @n = sort { $a <=> $b } keys %{ { map { $_ => 1 } @_ } };
    my @r;
    for my $n (@n) {
        if (@r && $n == $r[-1][1] + 1) { $r[-1][1] = $n } else { push @r, [$n, $n] }
    }
    return join ', ', map { $_->[0] == $_->[1] ? $_->[0] : "$_->[0]-$_->[1]" } @r;
}

# 4. Write the report.
my @md;
push @md, '# Coverage report', '';
push @md, sprintf('Generated %s from %d test runs. Reproduce with `make coverage`.',
                  strftime('%Y-%m-%d', localtime), scalar @files), '';

push @md, '## Summary', '', '| Metric | Hit | Total | Coverage |', '|---|---|---|---|';
for my $t (@order) {
    next unless $tot{$t};
    push @md, sprintf('| %s | %d | %d | %s |', $label{$t}, $hit{$t} // 0, $tot{$t}, pct($hit{$t}, $tot{$t}));
}
push @md, '';

push @md, '## By file', '', '| File | Line | Branch | FSM transition | Toggle |', '|---|---|---|---|---|';
for my $f (sort keys %ftot) {
    push @md, sprintf('| %s | %s | %s | %s | %s |', $f,
        map { pct($fhit{$f}{$_}, $ftot{$f}{$_}) } qw(line branch fsm_arc toggle));
}
push @md, '';

push @md, '## Not covered', '';
my $any = 0;
for my $f (sort keys %ftot) {
    my %miss;
    for my $p (values %pt) {
        next unless $p->{file} eq $f && !$p->{hit};
        next unless $p->{type} =~ /^(line|branch|fsm_arc|fsm_state)$/;
        push @{ $miss{$p->{type}} }, $p->{line};
    }
    next unless %miss;
    $any = 1;
    push @md, "**$f**", '';
    for my $t (qw(line branch fsm_state fsm_arc)) {
        next unless $miss{$t};
        push @md, sprintf('- %s: %s', $label{$t}, ranges(@{ $miss{$t} }));
    }
    push @md, '';
}
push @md, 'Everything except toggle coverage was hit at least once.', '' unless $any;

push @md, '## How to read this', '',
    '- **Line**: was this statement executed at least once.',
    '- **Branch**: did both sides of each `if` and `case` happen.',
    '- **FSM**: which states were reached and which transitions were taken.',
    '- **Toggle**: did each bit go 0 to 1 and 1 to 0. It is the noisiest metric, and a low number is normal here because the data and address buses are mostly small values.',
    '- A gap is a question, not a failure. Either a test is missing, or the code cannot be reached with this program set (for example illegal opcodes).',
    '';

my $notes = dirname($out) . '/coverage_notes.md';
if (-f $notes) {
    open my $nf, '<', $notes or die "$notes: $!\n";
    push @md, '## Notes', '', <$nf>, '';
    close $nf;
}

make_path(dirname($out));
open my $o, '>', $out or die "$out: $!\n";
print $o join("\n", @md), "\n";
close $o;

printf "wrote %s  (line %s, branch %s, toggle %s)\n", $out,
    pct($hit{line}, $tot{line}), pct($hit{branch}, $tot{branch}), pct($hit{toggle}, $tot{toggle});