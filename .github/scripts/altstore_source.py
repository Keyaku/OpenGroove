#!/usr/bin/env python3
"""The AltStore / SideStore source for a release: a JSON file listing the release's iOS app, attached to the release as
altstore-source.json, so the stable URL https://github.com/<repo>/releases/latest/download/altstore-source.json always
lists the latest release. AltStore Classic and SideStore sign the app on the device with the user's own Apple ID.

	.github/scripts/altstore_source.py TAG IPA REPO > altstore-source.json

TAG is the release's tag (v0.1.0), IPA the release's .ipa (its size is read), REPO owner/name.
"""
import datetime
import json
import os
import sys


def main() -> int:
	if len(sys.argv) != 4:
		print(__doc__.strip(), file=sys.stderr)
		return 2
	tag, ipa, repo = sys.argv[1:]
	version = tag.lstrip("v").split("-")[0]   # the bundle's version: numbers only (engine/ports/ios/build.sh)
	site = f"https://github.com/{repo}"
	icon = f"https://raw.githubusercontent.com/{repo}/main/packaging/macos/OpenGroove.png"
	about = ("An open-source engine that plays the 1998 PlayStation dance game from your own disc. "
		"No game data is included: the first start asks for a copy of your disc.")
	source = {
		"name": "OpenGroove",
		"identifier": "io.opengroove.source",
		"subtitle": "The OpenGroove engine's releases",
		"description": about,
		"iconURL": icon,
		"website": site,
		"apps": [{
			"name": "OpenGroove",
			"bundleIdentifier": "io.opengroove.engine",
			"developerName": "OpenGroove",
			"subtitle": "Play the 1998 dance game from your own disc",
			"localizedDescription": about,
			"iconURL": icon,
			"category": "games",
			"versions": [{
				"version": version,
				"buildVersion": "1",
				"date": datetime.date.today().isoformat(),
				"localizedDescription": f"OpenGroove {tag}: {site}/releases/tag/{tag}",
				"downloadURL": f"{site}/releases/download/{tag}/{os.path.basename(ipa)}",
				"size": os.path.getsize(ipa),
				"minOSVersion": "11.0",
			}],
			"appPermissions": {"entitlements": [], "privacy": {}},
		}],
		"news": [],
	}
	json.dump(source, sys.stdout, indent="\t", ensure_ascii=False)
	print()
	return 0


if __name__ == "__main__":
	sys.exit(main())
