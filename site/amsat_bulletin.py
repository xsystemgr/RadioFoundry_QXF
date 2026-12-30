#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 M17Forge contributors
"""AMSAT's daily TLE bulletin as a file of the site (data/amsat-tle.txt), for the Satellite TLE Update page.

amsat.org doesn't let another site's page read the bulletin, and GitHub Pages runs no proxy (functions/api/amsat-tle.js
is Cloudflare's). .github/workflows/amsat-tle.yml runs this every day, the release when it rebuilds the site.

amsat_bulletin.py OUT        fetches, checks and writes OUT; exit 1 with OUT as it was when the bulletin isn't usable
amsat_bulletin.py --self-test
"""
import json
import os
import sys
import tempfile
import urllib.request

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import satellite_tle as tle	# noqa: E402

MAX_BYTES = 1000000
ISS = 25544
# FM satellites of the page the bulletin leaves out: their elements come from SatNOGS DB, where the bulletin lacks them
EXTRA = {101101: "SO-131"}
SATNOGS = "https://db.satnogs.org/api/tle/?format=json&norad_cat_id=%d"
MAX_AGE_DAYS = 30	# as the page (static/js/satellite-tle.js)


def check(body, now=None):
	"""The bulletin's text when it holds a current ISS and no line the page would refuse; else SatelliteTleError"""
	if len(body) > MAX_BYTES:
		raise tle.SatelliteTleError("larger than %d bytes" % MAX_BYTES)
	try:
		text = body.decode("ascii")
	except UnicodeDecodeError as e:
		raise tle.SatelliteTleError("not a text bulletin: %s" % e)
	records = tle._parse_provider_text(text)
	iss = [r for r in records if r["catalog_id"] == ISS]
	if not iss:
		raise tle.SatelliteTleError("no ISS in it")
	if tle.validate_record(iss[0], now=now, max_age_days=MAX_AGE_DAYS)["stale"]:
		raise tle.SatelliteTleError("its ISS is over %d days old" % MAX_AGE_DAYS)
	return text


def with_extra(text, fetch, now=None):
	"""The bulletin with the EXTRA satellites it lacks appended, each only when its elements are current and valid"""
	have = {r["catalog_id"] for r in tle._parse_provider_text(text)}
	for number, name in EXTRA.items():
		if number in have:
			continue
		try:
			got = json.loads(fetch(SATNOGS % number))[0]
			record = {"catalog_id": number, "name": name, "line1": got["tle1"], "line2": got["tle2"]}
			if tle.validate_record(record, now=now, max_age_days=MAX_AGE_DAYS)["stale"]:
				raise tle.SatelliteTleError("over %d days old" % MAX_AGE_DAYS)
		except (OSError, ValueError, LookupError, TypeError, tle.SatelliteTleError) as e:
			print("amsat_bulletin: no %s: %s" % (name, e), file=sys.stderr)
			continue
		text = "%s\n%s\n%s\n%s\n" % (text.rstrip("\n"), name, record["line1"], record["line2"])
	return text


def get(url):
	request = urllib.request.Request(url, headers={"Accept": "*/*", "User-Agent": "M17Forge site TLE updater"})
	with urllib.request.urlopen(request, timeout=30) as r:
		return r.read(MAX_BYTES + 1)


def main(argv):
	if len(argv) != 2:
		print(__doc__.strip(), file=sys.stderr)
		return 2
	if argv[1] == "--self-test":
		return self_test()
	try:
		text = with_extra(check(get(tle.PROVIDER_URLS["amsat"])), get)
	except (OSError, tle.SatelliteTleError) as e:
		print("amsat_bulletin: not updated: %s" % e, file=sys.stderr)
		return 1
	out = os.path.abspath(argv[1])
	os.makedirs(os.path.dirname(out), exist_ok=True)
	fd, tmp = tempfile.mkstemp(dir=os.path.dirname(out))
	with os.fdopen(fd, "w", encoding="ascii", newline="") as f:
		f.write(text)
	os.chmod(tmp, 0o644)
	os.replace(tmp, out)
	print("amsat_bulletin: %d bytes" % len(text))
	return 0


def self_test():
	import datetime
	good = (b"SB KEPS @ AMSAT\n\nISS (ZARYA)\n"
		b"1 25544U 98067A   26317.20662175  .00008559  00000+0  16132-3 0  9990\n"
		b"2 25544  51.6325 282.6584 0007349  20.2588 339.8690 15.49346920594859\n")
	now = datetime.datetime(2026, 11, 14, tzinfo=datetime.timezone.utc)
	assert check(good, now) == good.decode()
	bad = {"an error page": b"<html>503</html>", "a wrong checksum": good.replace(b"0  9990", b"0  9991"),
	       "no ISS": good.replace(b"25544", b"25545"), "too large": good + b"\n" * MAX_BYTES, "not text": b"\xff" + good}
	for what, body in bad.items():
		try:
			check(body, now)
		except tle.SatelliteTleError:
			continue
		raise AssertionError(what + " accepted")
	try:
		check(good, now + datetime.timedelta(days=60))
		raise AssertionError("stale elements accepted")
	except tle.SatelliteTleError:
		pass
	extra = json.dumps([{"tle1": "1 A1101U 26227CP  26363.41546065  .00009931  00000-0  46238-3 0  9991",
			     "tle2": "2 A1101  97.4317  71.5402 0000265 196.5023 163.6203 15.20120360 13469"}])
	then = datetime.datetime(2026, 12, 30, tzinfo=datetime.timezone.utc)
	more = with_extra(good.decode(), lambda url: extra, then)
	assert [r["catalog_id"] for r in tle._parse_provider_text(more)] == [ISS, 101101]
	assert with_extra(more, lambda url: 1 / 0, then) == more	# already there: not asked for
	def down(url):
		raise OSError("down")
	print("(three lines \"no SO-131\" expected)", file=sys.stderr)
	for fetch, at in ((down, then), (lambda url: "[]", then), (lambda url: extra, then + datetime.timedelta(days=60))):
		assert with_extra(good.decode(), fetch, at) == good.decode()
	print("amsat_bulletin: self-test ok")
	return 0


if __name__ == "__main__":
	sys.exit(main(sys.argv))
