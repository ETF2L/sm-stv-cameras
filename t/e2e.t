#!/usr/bin/env perl
# Copyright 2026 ETF2L Contributors, Dave
#
# The end-to-end test of the stvcameras extension against a running server
# with the extension and the test plugin (tests/stvcameras-test/): the local
# test server of server/compose.yaml, 32-bit or 64-bit, or tf2-mini-server in
# CI. It drives the server over RCON and watches SourceTV with
# Games::TF2::Server::SourceTV. See the POD at the end.

use v5.36;
use FindBin qw($RealBin);
use lib "$RealBin/lib";

use Capture::Tiny qw(capture);
use Games::TF2::Demo::Vector;
use List::Util qw(max min);
use Math::Trig qw(pi rad2deg);
use POSIX      qw(fmod);
use Readonly;
use Syntax::Keyword::Defer;
use Test2::V0;
use Time::HiRes qw(sleep time);

use StvCameras::Test::Rcon;
use StvCameras::Test::Spectator;

# The test plugin's circle: its middle (cp_badlands' middle point), radius,
# height and period, and the view height it subtracts.
Readonly my @CENTER        => (0.0, 0.0, 292.0);
Readonly my $RADIUS        => 600.0;
Readonly my $HEIGHT        => 400.0;
Readonly my $PERIOD        => 20.0;
Readonly my $VIEW_HEIGHT   => 72.0;
Readonly my $TICK_INTERVAL => 0.015;

# Where the entity stands out of sight: the closed room of team 0's spawns.
Readonly my $HIDDEN => '-14500 14086 -14520';

# Origins are networked with 1/32 unit precision, angles with less.
Readonly my $ORIGIN_TOLERANCE => 0.5;
Readonly my $YAW_TOLERANCE    => 0.5;

Readonly my $SOURCETV_PORT_OFFSET => 5;
Readonly my $SETTLE_SECONDS       => 3.0;
Readonly my $TABLES_DEMO          => 'stvcameras-e2e';
Readonly my $RESTART_SECONDS      => 30;
Readonly my $RESTART_POLL_SECONDS => 0.5;

# The share of frame gaps longer than the snapshot interval allows.
Readonly my $CATCH_UP_SHARE => 0.01;

my $port = $ENV{STVCAMERAS_E2E_PORT} // 28015;
my $rcon = StvCameras::Test::Rcon->new(
	host     => $ENV{STVCAMERAS_E2E_HOST} // '127.0.0.1',
	port     => $port,
	password => $ENV{STVCAMERAS_E2E_PASSWORD} // 'tf2dev',
);
my $address = ($ENV{STVCAMERAS_E2E_ADDRESS} // ownAddress()) . ':' . ($ENV{STVCAMERAS_E2E_STV_PORT} // $port + $SOURCETV_PORT_OFFSET);

ok($rcon->run('sm exts list') =~ /SourceTV Cameras/, 'the extension is loaded') or bail_out('the extension is not loaded');

my $tables = $ENV{STVCAMERAS_E2E_TABLES} // recordTables();
my $delay  = cvar('tv_delay');
my %saved  = map { $_ => cvar($_) } qw(tv_maxrate tv_snapshotrate tv_transmitall);

{
	defer {
		$rcon->run('stvcameras_test_stop');
		$rcon->run(qq{$_ "$saved{$_}"}) foreach sort keys %saved;
	}

	# The signon of a spectator takes seconds at the default rate.
	$rcon->run('tv_maxrate 0');
	$rcon->run('tv_transmitall 1');
	$rcon->run(qq{stvcameras_test_center "@CENTER"});
	$rcon->run("stvcameras_test_radius $RADIUS; stvcameras_test_height $HEIGHT; stvcameras_test_period $PERIOD");
	$rcon->run('stvcameras_test_live 0; stvcameras_test_hide ""');

	restartRound();

	subtest 'the entity is on the circle at tv_snapshotrate 16' => sub { checkCircle(16) };
	subtest 'StvCameras_GetHeldTicks tells the held frames'     => \&checkHeldTicks;
	subtest 'the entity is on the circle at tv_snapshotrate 66' => sub { checkCircle(66) };
	subtest 'the entity is handed back after the rewrites'      => \&checkHandBack;
	subtest 'without tv_transmitall the PVS data is rewritten'  => \&checkCulling;
}

my $stats = $rcon->run('stvcameras_stats');
ok($stats =~ /^\s*0\s+encoding/m && $stats =~ /^\s*0\s+the engine's frames/m, 'no rewrite failed to encode or found a broken layout')
  or diag($stats);

done_testing;

sub checkCircle ($rate) {
	$rcon->run("tv_snapshotrate $rate");
	my $entity = startCircle();
	my @tracks = watch($entity, 5);
	my @wrong  = offCircle(@tracks);
	ok(@tracks && !@wrong, "every frame has the entity on the circle at tv_snapshotrate $rate")
	  or diag(scalar(@tracks) . ' frames, ' . scalar(@wrong) . ' wrong, first: ' . ($wrong[0] // '-'));

	my $expectedGap = int(1.0 / ($rate * $TICK_INTERVAL) + 0.5);
	my @gaps        = map { $tracks[$_]{tick} - $tracks[ $_ - 1 ]{tick} } 1 .. $#tracks;

	# A server frame that catches up two ticks makes a longer gap now and then.
	my @longGaps = grep { $_ > $expectedGap + 1 } @gaps;
	ok(@gaps && @longGaps <= $CATCH_UP_SHARE * @gaps && max(@gaps) <= 2 * $expectedGap + 1, "frames come every $expectedGap ticks or so")
	  or diag(scalar(@gaps) . " gaps, longer than " . ($expectedGap + 1) . ": @longGaps");
	return;
}

sub checkHeldTicks () {
	my $reply = $rcon->run('stvcameras_test_status');
	my ($first, $last, $now) = $reply =~ /held (-?\d+) to (-?\d+), server tick (\d+)/;
	ok(defined $first && $first > 0, 'there are held frames') or return diag($reply);

	my $heldSeconds = ($last - $first) * $TICK_INTERVAL;
	ok(abs($heldSeconds - $delay) < 1.0 && $now - $last <= 5, 'the held frames span tv_delay up to the live tick')
	  or diag(sprintf('%.2f s held, newest %d ticks before the server', $heldSeconds, $now - $last));
	return;
}

sub checkHandBack () {
	$rcon->run('stvcameras_test_hide ""');
	my $entity = startCircle();

	# The spectator is in before the stop, so that it gets the last rewritten
	# frames (up to two seconds ahead of the broadcast) and those after them.
	my $spectator = StvCameras::Test::Spectator->new(address => $address, tables => $tables, entity => $entity);
	defer { $spectator->disconnect }
	$spectator->watch(2.5);
	my ($stopped) = $rcon->run('stvcameras_test_stop') =~ /stopped after tick (\d+)/;
	my @seen = $spectator->watch(3.5)->tracks;

	my @rewritten = grep { $_->{tick} <= $stopped } @seen;
	my @live      = grep { $_->{tick} > $stopped } @seen;
	my $stillAt   = circlePoint(0);
	my @wrongLive = map { $_->{tick} } grep { !defined $_->{origin} || $_->{origin}->distance($stillAt) > $ORIGIN_TOLERANCE } @live;

	ok(@rewritten && !offCircle(@rewritten), 'frames up to the last rewrite have the entity on the circle')
	  or diag(scalar(@rewritten) . " frames up to tick $stopped");
	ok(@live && !@wrongLive, 'every frame after the last rewrite has the entity where it stands')
	  or diag(scalar(@live) . " frames, wrong at @wrongLive[0 .. min( 4, $#wrongLive )]");
	return;
}

sub checkCulling () {
	skip_all('SourceTV Manager is not loaded') unless $rcon->run('sm exts list') =~ /SourceTV Manager/;
	defer {
		$rcon->run('stvcameras_test_hide ""');
		$rcon->run('stvcameras_test_view chase');
		$rcon->run('tv_transmitall 1');
	}
	$rcon->run('tv_transmitall 0');
	$rcon->run('stvcameras_test_view fixed');
	$rcon->run(qq{stvcameras_test_hide "$HIDDEN"});

	# Stopped before its first rewrite: the entity stays in its hiding place.
	my ($hiddenEntity) = $rcon->run('stvcameras_test_start') =~ /camera (\d+)/;
	$rcon->run('stvcameras_test_stop');
	sleep($delay + $SETTLE_SECONDS);
	my @hidden = watch($hiddenEntity, 4);
	my $sent   = grep { defined $_->{origin} } @hidden;
	ok(@hidden && !$sent, 'an entity standing out of sight is culled while not rewritten')
	  or diag(scalar(@hidden) . " frames, $sent with the entity");

	my $entity = startCircle();
	my @seen   = watch($entity, 4);
	my @wrong  = offCircle(@seen);
	ok(@seen && !@wrong, 'the entity is seen on the circle while rewritten')
	  or diag(scalar(@seen) . ' frames, ' . scalar(@wrong) . ' wrong, first: ' . ($wrong[0] // '-'));
	return;
}

# A round restart respawns the test entity under a new index: the checks run
# in a fresh round, past the first one after the server's start, which comes
# seconds late on a server that has just loaded its map.
sub restartRound () {
	my $rounds = roundsStarted();
	$rcon->run('mp_waitingforplayers_cancel 1; mp_restartgame 1');
	my $deadline = time + $RESTART_SECONDS;
	while (roundsStarted() == $rounds) {
		die "no round restart within $RESTART_SECONDS seconds\n" if time > $deadline;
		sleep($RESTART_POLL_SECONDS);
	}
	return;
}

sub roundsStarted () {
	my ($rounds) = $rcon->run('stvcameras_test_status') =~ /rounds (\d+)/;
	die "stvcameras_test_status tells no rounds\n" unless defined $rounds;
	return $rounds;
}

# Starts the circle and waits until the broadcast has its rewritten frames.
sub startCircle () {
	my ($entity) = $rcon->run('stvcameras_test_start') =~ /camera (\d+)/;
	die "stvcameras_test_start named no entity\n" unless defined $entity;
	sleep($delay + $SETTLE_SECONDS);
	return $entity;
}

# The frames SourceTV sends of the entity during that many seconds.
sub watch ($entity, $seconds) {
	my $spectator = StvCameras::Test::Spectator->new(address => $address, tables => $tables, entity => $entity);
	defer { $spectator->disconnect }
	return $spectator->watch($seconds)->tracks;
}

# The frames whose entity is not where and how the circle puts it.
sub offCircle (@tracks) {
	my @wrong;
	foreach my $track (@tracks) {
		my $tick  = $track->{tick};
		my $point = circlePoint($tick);
		if (!defined $track->{origin}) {
			push @wrong, "$tick: absent";
		}
		elsif ($track->{origin}->distance($point) > $ORIGIN_TOLERANCE) {
			push @wrong, "$tick: at $track->{origin}, circle $point";
		}
		elsif (yawDifference($track->{angles}->y, circleYaw($tick)) > $YAW_TOLERANCE) {
			push @wrong, sprintf('%d: yaw %.2f, circle %.2f', $tick, $track->{angles}->y, circleYaw($tick));
		}
		elsif (($track->{simulationTick} // -1) != $tick) {
			push @wrong, "$tick: simulation tick " . ($track->{simulationTick} // 'none');
		}
	}
	return @wrong;
}

sub circleRadians ($tick) {
	return 2.0 * pi * $tick * $TICK_INTERVAL / $PERIOD;
}

sub circlePoint ($tick) {
	my $angle = circleRadians($tick);
	return Games::TF2::Demo::Vector->new(
		x => $CENTER[0] + cos($angle) * $RADIUS,
		y => $CENTER[1] + sin($angle) * $RADIUS,
		z => $CENTER[2] + $HEIGHT - $VIEW_HEIGHT,
	);
}

sub circleYaw ($tick) {
	return rad2deg(circleRadians($tick), 1) + 90.0;
}

# The smaller angle between two yaws in degrees.
sub yawDifference ($yaw, $other) {
	my $difference = fmod($yaw - $other + 180.0, 360.0);
	$difference += 360.0 if $difference < 0;
	return abs($difference - 180.0);
}

sub cvar ($name) {
	my ($value) = $rcon->run($name) =~ /"\Q$name\E" = "([^"]*)"/;
	die "cvar $name not found\n" unless defined $value;
	return $value;
}

# A demo of this server build, for the spectator's send tables; the local
# test server writes its demos to server/demos.
sub recordTables () {
	$rcon->run('tv_stoprecord');
	$rcon->run("tv_record demos/$TABLES_DEMO");
	sleep($SETTLE_SECONDS);
	$rcon->run('tv_stoprecord');
	my $path = "$RealBin/../server/demos/$TABLES_DEMO.dem";
	die "no tables demo at $path\n" unless -s $path;
	return $path;
}

# The address SourceTV answers on: it ignores packets from loopback.
sub ownAddress () {
	my ($stdout, $stderr, $exit) = capture { system('ip', '-4', '-o', 'addr', 'show', 'eth0') };
	my ($ip) = $stdout =~ /inet ([\d.]+)/;
	die "no IPv4 address on eth0 (set STVCAMERAS_E2E_ADDRESS): $stderr\n" unless $exit == 0 && $ip;
	return $ip;
}

__END__

=head1 NAME

t/e2e.t - End-to-end test of the stvcameras extension

=head1 SYNOPSIS

	prove -v t/e2e.t

=head1 DESCRIPTION

Runs against a server with SourceTV, the extension and the test plugin of
tests/stvcameras-test/. A run takes about two minutes. It restarts the round
first, since a round restart respawns the test entity under a new index.

=over

=item * the extension is loaded (bails out otherwise);

=item * every frame a spectator gets has the entity on the circle at the
frame's tick, turned along it, with the tick as its simulation time, at
tv_snapshotrate 16 and 66, and the frames come in the rhythm of the rate, a
rare longer gap of a server frame that catches up two ticks aside;

=item * StvCameras_GetHeldTicks tells about tv_delay of held frames;

=item * after the rewrites stop, the first frame after the last rewritten one
already has the entity back where it stands on the server;

=item * with tv_transmitall 0 and a fixed camera over the circle, an entity
standing out of sight is culled while not rewritten and seen on the circle
while rewritten; needs SourceTV Manager, skipped without it;

=item * no rewrite failed to encode or found a broken layout.

=back

=head1 ENVIRONMENT

Without these the test uses the local test server of server/compose.yaml.

=over

=item STVCAMERAS_E2E_HOST, STVCAMERAS_E2E_PORT, STVCAMERAS_E2E_PASSWORD

RCON: default 127.0.0.1, 28015 and tf2dev.

=item STVCAMERAS_E2E_ADDRESS

The address SourceTV is reached on, not 127.0.0.1, which it ignores; default
the IPv4 address of eth0.

=item STVCAMERAS_E2E_STV_PORT

The SourceTV port; default the RCON port plus 5.

=item STVCAMERAS_E2E_TABLES

A demo the server recorded, for its send tables; without it the test records
one into server/demos/, where the local test server writes its demos.

=back

=cut
