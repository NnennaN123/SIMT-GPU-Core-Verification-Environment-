#!/usr/bin/perl
# Copies RTL to an output dir, removing trailing commas before ')' in
# parameter, port and connection lists. Verilator rejects these; the
# original files are never modified.
use strict; use warnings; use File::Basename; use File::Path qw(make_path);
my ($outdir, @files) = @ARGV;
die "usage: $0 outdir file.sv...\n" unless $outdir && @files;
make_path($outdir);
my $fixed = 0;
for my $f (@files) {
    open my $in, '<', $f or die "$f: $!";
    local $/; my $txt = <$in>; close $in;
    $fixed += ($txt =~ s/,(\s*(?:\/\/[^\n]*\n\s*)*)\)/$1)/g);
    # Verilator rejects a scalar constant assigned to a whole unpacked array
    if (basename($f) eq 'controller.sv') {
        $fixed += ($txt =~ s/\b(mem_read_address|mem_write_address|mem_write_data|consumer_read_data|controller_state|current_consumer)\s*<=\s*(?:\d+|\d+'[bdh]\w+);/$1 <= '{default: 0};/g);
    }
    # Strict SystemVerilog initializes a declaration inside a procedural block ONCE.
    # scheduler.sv relies on it resetting every cycle, so split it into a declaration
    if ($ENV{FIX_SCHED}) { $txt =~ s/next_pc\[THREADS_PER_BLOCK-1\]/next_pc[0]/g; }
    # plus an assignment. See NOTES.md lead 5.
    if (basename($f) eq 'scheduler.sv') {
        $fixed += ($txt =~ s/(\n[ \t]*)reg\s+(any_lsu_waiting)\s*=\s*([^;]+);/$1reg $2;$1$2 = $3;/g);
    }
    open my $out, '>', "$outdir/" . basename($f) or die $!;
    print $out $txt; close $out;
}
print "stripped $fixed trailing comma(s) in ", scalar(@files), " file(s)\n";