# Copyright 2026 ETF2L Contributors, Dave

use v5.36;
use Object::Pad 0.800;

class StvCameras::Test::Rcon {
	use IO::Socket::IP;
	use Readonly;

	Readonly my $TYPE_EXECCOMMAND   => 2;
	Readonly my $TYPE_AUTH_RESPONSE => 2;
	Readonly my $TYPE_AUTH          => 3;
	Readonly my $AUTH_REFUSED_ID    => -1;

	field $host     :param = '127.0.0.1';
	field $port     :param;
	field $password :param;
	field $timeout  :param = 15;
	field $socket;
	field $nextId = 1;

	ADJUST {
		$socket = IO::Socket::IP->new(PeerHost => $host, PeerPort => $port, Timeout => $timeout)
		  or die "RCON: cannot connect to $host:$port: $@\n";
		$self->_send($TYPE_AUTH, $password);

		# The server answers with an empty response before the auth response.
		while (1) {
			my ($id, $type) = $self->_receive;
			next unless $type == $TYPE_AUTH_RESPONSE;
			die "RCON: the password was refused by $host:$port\n" if $id == $AUTH_REFUSED_ID;
			last;
		}
	}

	# Runs a command and returns what the server printed for it. An empty
	# command sent after it marks the end of its answer, which may come in
	# several packets.
	method run ($command) {
		my $commandId = $self->_send($TYPE_EXECCOMMAND, $command);
		my $markerId  = $self->_send($TYPE_EXECCOMMAND, '');
		my $output    = '';
		while (1) {
			my ($id, undef, $body) = $self->_receive;
			return $output   if $id == $markerId;
			$output .= $body if $id == $commandId;
		}
	}

	method _send ($type, $body) {
		my $id      = $nextId++;
		my $payload = pack('l<l<', $id, $type) . $body . "\0\0";
		$socket->print(pack('l<', length $payload) . $payload) or die "RCON: cannot send: $!\n";
		return $id;
	}

	method _receive () {
		my $size = unpack('l<', $self->_read(4));
		my ($id, $type, $body) = unpack('l<l<a*', $self->_read($size));
		$body =~ s/\0\0\z//;
		return ($id, $type, $body);
	}

	method _read ($count) {
		my $data = '';
		while (length $data < $count) {
			my $read = $socket->sysread($data, $count - length $data, length $data);
			die "RCON: cannot read: $!\n" unless defined $read;
			die "RCON: the server closed the connection\n" if $read == 0;
		}
		return $data;
	}
}

1;

__END__

=head1 NAME

StvCameras::Test::Rcon - The Source RCON protocol for the end-to-end test

=head1 SYNOPSIS

	my $rcon = StvCameras::Test::Rcon->new( port => 28015, password => 'tf2dev' );
	print $rcon->run('sm exts list');

=head1 DESCRIPTION

A blocking RCON client over TCP. The constructor connects and logs in and
dies when the server cannot be reached or refuses the password.

=head1 METHODS

=head2 run

Runs a command and returns everything the server printed for it, also when
the answer spans several packets; an empty string for a command that prints
nothing.

=cut
