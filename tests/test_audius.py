"""The track parser (src/json.c + src/audius.c, built as build/audius_dump) against Python's json.

Synthetic responses with the structure of /v1/tracks/trending (Ф0 of docs/PLAN.md): every field
kind, nested objects and arrays, UTF-8 and \\u escapes (Cyrillic, emoji = surrogate pairs), long
strings, tracks that must be dropped. Real responses saved by hand can be checked too:
AUDIUS_JSON=a.json:b.json (they are not in the repo).
"""
import json, os, random, subprocess, tempfile, unittest

ROOT = os.path.join(os.path.dirname(__file__), '..')
DUMP = os.path.join(ROOT, 'build', 'audius_dump')

WORDS = ['Kitty', 'Neo', 'Chronicle', 'Снег', 'Ночь', 'ZX', 'Spectrum', '🎮', '🔥', 'Beat', 'é',
         'Ж', '日本', 'a\\b', 'quote"d', 'tab\there', 'line\nnext', '/slash/']


def cut(s, size):
    """Python model of copy() / the scanner: the longest prefix of at most size - 1 bytes of UTF-8
    that ends where a character starts."""
    b = s.encode()
    n = size - 1
    if len(b) <= n:
        return s
    while n and (b[n] & 0xC0) == 0x80:
        n -= 1
    return b[:n].decode()


def val_cut(s):
    """The scanner keeps JS_VAL_MAX - 1 = 159 bytes of a string, whole characters."""
    return cut(s, 160)


def esc(s):
    return s.replace('\\', '\\\\').replace('\t', '\\t').replace('\n', '\\n').replace('\r', '\\r')


def words(r, n):
    return ' '.join(r.choice(WORDS) for _ in range(n))


def track(r, i):
    host = r.choice(['val011.open-audio-validator.com', 'audius-content-8.figment.io',
                     'creatornode.audius.co'])
    cid = 'baeaaaiqse' + ''.join(r.choice('abcdefghijklmnopqrstuvwxyz234567') for _ in range(49))
    art = None if r.random() < 0.15 else {
        '150x150': 'https://%s/content/%s/150x150.jpg' % (host, cid),
        '480x480': 'https://%s/content/%s/480x480.jpg' % (host, cid),
        '1000x1000': 'https://%s/content/%s/1000x1000.jpg' % (host, cid),
        'mirrors': [r.choice(['https://v.monophonic.digital', 'https://creatornode.audius.co',
                              'https://audius-creator-15.theblueprint.xyz',
                              'https://a-very-long-host-name-of-a-content-node.example.org'])
                    for _ in range(r.randint(0, 5))]}
    t = {
        'access': {'stream': r.random() > 0.1, 'download': r.random() > 0.5},
        'artwork': art,
        'description': words(r, r.randint(0, 80)),
        'duration': r.randint(1, 7200),
        'field_visibility': {'genre': True, 'mood': True, 'tags': True, 'share': True},
        'genre': words(r, r.randint(1, 3)),
        'id': ''.join(r.choice('ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz0123456789')
                      for _ in range(r.randint(5, 7))),
        'is_available': r.random() > 0.05,
        'is_delete': r.random() < 0.05,
        'is_streamable': r.random() > 0.05,
        'is_stream_gated': False,
        'play_count': r.randint(0, 4000000000),
        'remix_of': {'tracks': [{'parent_track_id': 'x%d' % k, 'user': {'name': 'nested'}}
                                for k in range(r.randint(0, 2))]},
        'stream_conditions': None,
        'tags': words(r, 4),
        'title': words(r, r.randint(1, 30)),
        'user': {'id': ''.join(r.choice('abcXYZ0129') for _ in range(r.randint(3, 20))), 'artwork': {'150x150': 'https://nope/150.jpg', 'mirrors': ['https://decoy']}, 'handle': 'h%d_%s' % (i, words(r, 1)),
                 'name': words(r, r.randint(1, 12)), 'profile_picture': {'150x150': 'https://pp/x.jpg'},
                 'follower_count': r.randint(0, 99999), 'is_verified': r.random() > 0.5},
        'followee_reposts': [], 'bpm': r.choice([None, 120.5, 98]), 'mood': None,
        'stream': {'url': 'https://%s/tracks/cidstream/%s?signature=%s' % (
                       host, cid, ''.join(r.choice('0123456789abcdef%7B22') for _ in range(r.randint(300, 650)))),
                   'mirrors': ['https://m%d.%s' % (k, host) for k in range(r.randint(0, 4))]},
    }
    keys = list(t)
    r.shuffle(keys)
    return {k: t[k] for k in keys}


def expected(data):
    lines = []
    for t in data['data']:
        if not (t['access']['stream'] and t['is_streamable'] and t['is_available'] and not t['is_delete']):
            continue
        art = ''
        flags = 1
        a = t.get('artwork')
        if a and len(a['150x150'].encode()) < 128:
            art, flags = a['150x150'], 3
        am = [m for m in (a or {}).get('mirrors', [])
              if len(m.encode()) < 48][:3]
        lines.append('\t'.join([esc(cut(val_cut(t['id']), 16)), str(t['duration']), str(t['play_count']),
                                str(flags), esc(cut(val_cut(t['title']), 128)),
                                esc(cut(val_cut(t['user']['name']), 64)),
                                esc(cut(val_cut(t['user']['handle']), 32)) + '/' +
                                esc(cut(val_cut(t['user']['id']), 16)),
                                esc(cut(val_cut(t['genre']), 32)), esc(art), ' '.join(map(esc, am))]))
    return lines


def expected_stream(data):
    """the lines of expected() with the stream fields (audius_dump FILE SEED s)"""
    lines = []
    for line, t in zip(expected(data), [t for t in data['data'] if t['access']['stream'] and
                                         t['is_streamable'] and t['is_available'] and not t['is_delete']]):
        st = t.get('stream') or {}
        url = st.get('url', '')
        cut = int(len(url) > 639)
        mir = [m for m in st.get('mirrors', [])][:3]
        mir = [m for m in mir if len(m) < 48]
        lines.append('\t'.join([line, str(cut), url[:639]] + mir))
    return lines


def run_dump(path, seed, stream=False):
    out = subprocess.run([DUMP, path, str(seed)] + (['s'] if stream else []), capture_output=True,
                         check=True).stdout.decode()
    # The host helper is also built on Windows, where stdout uses CRLF.
    lines = out.splitlines()
    return lines[:-1], lines[-1]


class TestTracks(unittest.TestCase):
    def check(self, data, text):
        with tempfile.NamedTemporaryFile('wb', suffix='.json', delete=False) as f:
            f.write(text)
        try:
            for stream, want in ((False, expected(data)), (True, expected_stream(data))):
                for seed in (0, 1, 7, 12345):
                    got, tail = run_dump(f.name, seed, stream)
                    self.assertEqual(tail, 'count %d err 0' % len(want), 'seed %d' % seed)
                    self.assertEqual(got, want, 'seed %d stream %d' % (seed, stream))
        finally:
            os.unlink(f.name)

    def test_synthetic(self):
        for k in range(6):
            r = random.Random(k)
            data = {'data': [track(r, i) for i in range(r.randint(0, 40))]}
            if k % 2:
                data = {'meta': {'x': [1, 2, {'data': [{'id': 'decoy'}]}]}, **data, 'latest': None}
            self.check(data, json.dumps(data, ensure_ascii=bool(k % 3 == 0),
                                        indent=None if k < 3 else 1).encode())

    def test_saved(self):
        for path in filter(None, os.environ.get('AUDIUS_JSON', '').split(':')):
            with open(path, 'rb') as f:
                text = f.read()
            self.check(json.loads(text), text)


if __name__ == '__main__':
    unittest.main()
