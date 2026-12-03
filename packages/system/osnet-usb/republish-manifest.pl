#!/usr/bin/perl
#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL"), version 1.0.
# You may only use this file in accordance with the terms of version
# 1.0 of the CDDL.
#
# A full copy of the text of the CDDL should have accompanied this
# source.  A copy of the CDDL is also available via the Internet at
# http://www.illumos.org/license/CDDL.
#

#
# Copyright 2026 Ignacio Soriano
#

# Turn an OpenIndiana package manifest (pkgrecv --raw) into ours, for the
# ports that republish an OS package with patched files (hal-ntfs,
# system-header-int8):
#
#   oi-republish-manifest.pl --version PKG_VERSION --human HUMAN_VERSION
#       --what "TEXT" --replace "path1 path2 ..." [--depend FMRI ...]
#       [--append FRAGMENT ...] < oi-manifest > our-manifest
#
# - pkg.fmri: same name, our version, no publisher (pkgsend --fmri-in-manifest);
# - pkg.human-version HUMAN_VERSION; pkg.description gets ", with TEXT
#   (OpenIndiana project)" appended;
# - file actions of the replaced paths: payload from the proto area by path
#   (hash, size and ELF attributes dropped, pkgsend computes them), owner,
#   group, mode and variants kept;
# - every other action unchanged (payload from the raw directory);
# - extra require dependencies (--depend), and an incorporate dependency on
#   the OS build the version names, so a pkg update to a newer osnet build
#   stops until the port is rebuilt instead of putting the stock package back;
# - the actions of each --append fragment (new files, with payload from the
#   proto area by path, and e.g. driver actions), after the package's own.

use strict;
use warnings;
use Getopt::Long;

my ($version, $human, $what, $replace) ;
my (@depends, @appends);
GetOptions('version=s' => \$version, 'human=s' => \$human,
    'what=s' => \$what, 'replace=s' => \$replace,
    'depend=s' => \@depends, 'append=s' => \@appends)
    or die "bad options\n";
die "usage: $0 --version V --human H --what T --replace P [--depend F]\n"
    unless defined $version && defined $human && defined $what &&
    defined $replace;

my %replaced = map { ($_ => 1) } split ' ', $replace;
my (%seen, %seen_path, $name, $have_desc);

while (my $line = <STDIN>) {
	chomp $line;
	if ($line =~ m{^set name=pkg\.fmri value=pkg://[^/]+/([^@]+)@}) {
		$name = $1;
		print "set name=pkg.fmri value=pkg:/$name\@$version\n";
		next;
	}
	if ($line =~ /^set name=pkg\.human-version /) {
		print "set name=pkg.human-version value=\"$human\"\n";
		next;
	}
	if ($line =~ /^set name=pkg\.description value="(.*)"\s*$/) {
		print "set name=pkg.description value=\"$1, with $what " .
		    "(OpenIndiana project)\"\n";
		$have_desc = 1;
		next;
	}
	if ($line =~ /^file \S+ .*\bpath=(\S+)/ && $replaced{$1}) {
		my $path = $1;
		# keep every attribute that does not describe the payload
		# (owner, group, mode, variants, facets, reboot-needed,
		# restart_fmri); pkgsend recomputes hashes, sizes and ELF data
		my @attrs = split ' ', $line;
		shift @attrs;	# "file"
		shift @attrs;	# payload hash
		my @keep = grep { !/^(?:chash|elfarch|elfbits|elfhash|
		    pkg\.content-hash|pkg\.csize|pkg\.size|path)=/x } @attrs;
		for my $attr (qw(owner group mode)) {
			die "$path: no $attr\n" unless grep { /^$attr=/ } @keep;
		}
		print join(' ', "file path=$path", @keep), "\n";
		$seen{$path} = 1;
		next;
	}
	$seen_path{$1} = 1 if $line =~ /\bpath=(\S+)/;
	print "$line\n";
}
die "no pkg.fmri in the manifest\n" unless defined $name;
print "set name=pkg.description value=\"$name, with $what " .
    "(OpenIndiana project)\"\n" unless $have_desc;
print "depend fmri=$_ type=require\n" for @depends;
for my $fragment (@appends) {
	open(my $fh, '<', $fragment) or die "$fragment: $!\n";
	while (my $line = <$fh>) {
		next if $line =~ /^\s*(?:#|$)/;
		die "$fragment: $1 already in the manifest\n"
		    if $line =~ /\bpath=(\S+)/ && $seen_path{$1};
		print $line;
	}
	close($fh);
}
(my $osnet = $version) =~ s/^0\.5\.11,5\.11-/0.5.11-/;
$osnet =~ s/\.\d+$//;
print "depend fmri=consolidation/osnet/osnet-incorporation\@$osnet " .
    "type=incorporate\n";

for my $p (sort keys %replaced) {
	die "$p: not in OpenIndiana's manifest\n" unless $seen{$p};
}
