# Copyright 2026 ETF2L Contributors, Dave

use v5.36;
use Object::Pad 0.800;

class StvCameras::Test::Spectator {
	use Games::TF2::Server::SourceTV;
	use Readonly;
	use Time::HiRes qw(time);

	Readonly my $POLL_MILLISECONDS => 50;
	Readonly my $SIGNON_SECONDS    => 60;

	field $address :param;
	field $tables  :param;
	field $entity  :param;
	field $server;
	field $signonTick;
	field @tracks;

	ADJUST {
		$server = Games::TF2::Server::SourceTV->new(address => $address, tables => $tables, name => 'stvcameras e2e');
		$server->subscribe(entity => $entity);
		my $deadline = time + $SIGNON_SECONDS;
		while ($server->phase ne 'in_game') {
			die "SourceTV at $address: no signon within $SIGNON_SECONDS seconds\n" if time > $deadline;
			$self->_poll;
		}
	}

	# Follows SourceTV for that many seconds, remembering the entity in every
	# frame it is sent.
	method watch ($seconds) {
		my $deadline = time + $seconds;
		$self->_poll while time < $deadline;
		return $self;
	}

	# What SourceTV sent of the entity, one hash per frame: its tick, and the
	# origin, angles and simulation tick of the entity, undef when absent.
	method tracks () {
		return @tracks;
	}

	method disconnect () {
		$server->disconnect('done') unless $server->phase eq 'disconnected';
		return $self;
	}

	method _poll () {
		die "SourceTV at $address disconnected\n" if $server->phase eq 'disconnected';
		foreach my $event ($server->poll($POLL_MILLISECONDS)) {
			# The signon's snapshot comes before the frames SourceTV sends in its
			# rhythm.
			$signonTick = $event->tick if $event isa Games::TF2::Server::Event::InGame;
			next unless $event isa Games::TF2::Server::Event::EntityFrame;
			next unless defined $signonTick && $event->tick > $signonTick;
			my ($seen) = grep { $_->index == $entity } $event->entities;
			push @tracks, $self->_track($event->tick, $seen);
		}
		return;
	}

	method _track ($tick, $seen) {
		return {tick => $tick} unless $seen && $seen->present;
		my $props = $seen->props;
		return {
			tick           => $tick,
			origin         => $props->{m_vecOrigin},
			angles         => $props->{m_angRotation},
			simulationTick => $seen->simulation_tick,
		};
	}
}

1;

__END__

=head1 NAME

StvCameras::Test::Spectator - A headless SourceTV spectator of one entity

=head1 SYNOPSIS

	my $spectator = StvCameras::Test::Spectator->new( address => '172.20.0.2:28020', tables => 'server.dem', entity => 123 );
	foreach my $track ( $spectator->watch(5)->tracks ) {
		say $track->{tick}, ' ', $track->{origin} // 'absent';
	}

=head1 DESCRIPTION

Connects to SourceTV with L<Games::TF2::Server::SourceTV> and waits for the
signon to complete. It reports the entity in every frame SourceTV sends while
C<watch> runs; between calls the connection stands still, so calls should
follow each other closely.

=head1 METHODS

=head2 watch

Follows SourceTV for that many seconds; returns the spectator.

=head2 tracks

One hash per frame: C<tick>, and C<origin>, C<angles> (both
L<Games::TF2::Demo::Vector>) and C<simulationTick> while the entity was sent;
only C<tick> when it was not.

=head2 disconnect

Leaves SourceTV.

=cut
