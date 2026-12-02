#!/usr/bin/env python3
"""A peer whose map is not the referee's is refused at load, by name (Msg::Loaded).

Each client reports the map it built (sim::mapDigest: tiles, heights, features, the
.ota and the header values the sim reads) with its Loaded; the server compares it with
the referee's and, before the first tick, calls the start off for the whole room with
a message naming the player, instead of letting the game desync later. Headless --mpai
games on a random Acid map (recipe 14, 64 x 64, with acid):

  mismatch  TA_TEST_MAP_DIGEST_XOR=1 (debug client) reports another digest: the client
            ends at tick 0 with "game not started: player ... generated the map
            differently from the server", the digest it names as theirs is the one the
            client printed, the server's is that one XOR 1, and the server logs the
            refused start
  normal    the same map without it: the game runs to its time limit, err=none, and the
            server logs that it compared the client's digest -- nonzero, and the one the
            client printed -- with the referee's and found them equal (so a client that
            reported nothing, 0, which the server does not compare, would fail here)
"""
import argparse
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile
from server_public_test import server

# ~gen1~ + recipe 14: seed, world 6 (Acid), 64 x 64 cells, 2 players, trees, rocks,
# metal, water, hills, shoreline, islands.
MAP = '~gen1~' + struct.pack('<HQBHHBBBBBBBB', 14, 4242, 6, 64, 64, 2, 128, 96, 128, 128, 128, 128, 0).hex()


def play(a, root, name, extra_env):
    work = root / name
    work.mkdir()
    with server(a.server.resolve(), a.data.resolve(), work, '--no-auth', '--seed', '1') as (port, _, process):
        env = dict(os.environ, HOME=str(work), XDG_DATA_HOME=str(work), XDG_CONFIG_HOME=str(work),
                   TA_HEADLESS='1', SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', **extra_env)
        env.pop('TA_AI_LEVEL', None)
        result = subprocess.run([str(a.client.resolve()), 'game', MAP, '--data', str(a.data.resolve()),
                                 '--server', '127.0.0.1', '--serverport', str(port), '--mpai', '--time', '5'],
                                env=env, capture_output=True, text=True, timeout=600)
        out = result.stdout + result.stderr
        done = re.search(r'mp-headless done: tick=(\d+) hash=\S+ units=\d+ err=(.*?) end=', out)
        assert done, out[-4000:]
        reported = re.findall(r'^loaded: reporting map digest ([0-9a-f]{16})$', out, re.M)
        assert len(reported) == 1, out[-4000:]
        return result.returncode, int(done[1]), done[2], (work / 'log').read_text(), int(reported[0], 16)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--server', type=Path, required=True)
    ap.add_argument('--client', type=Path, required=True)
    ap.add_argument('--data', type=Path, required=True)
    a = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix='ta-map-digest-') as tmp:
        root = Path(tmp)
        code, tick, err, log, sent = play(a, root, 'mismatch', {'TA_TEST_MAP_DIGEST_XOR': '1'})
        print('mismatch: exit %d tick %d err=%s' % (code, tick, err))
        assert code != 0 and tick == 0, (code, tick, err)
        m = re.match(r'game not started: player "[^"]*" \(seat 1\) generated the map differently from the '
                     r'server \(map digest: server ([0-9a-f]{16}), theirs ([0-9a-f]{16})\) -- their install data '
                     r'likely differs$', err)
        assert m, err
        assert int(m[2], 16) == sent and int(m[1], 16) == sent ^ 1, (m[1], m[2], '%016x' % sent)
        assert 'start refused' in log and 'ended (start refused: map differs)' in log, log[-4000:]
        code, tick, err, log, sent = play(a, root, 'normal', {})
        print('normal: exit %d tick %d err=%s digest %016x' % (code, tick, err, sent))
        assert code == 0 and tick > 0 and err == 'none', (code, tick, err)
        assert sent != 0, 'the client reported no map digest'
        matched = re.findall(r'map digest ([0-9a-f]{16}) matches the referee\'s', log)
        assert matched == ['%016x' % sent], (matched, '%016x' % sent, log[-4000:])
        assert '!= referee' not in log, log[-4000:]
    print('PASS map digest: a peer that built another map is refused at load by name; a normal game starts')


if __name__ == '__main__':
    main()
