#!/usr/bin/env python3
"""Write the Sparkle appcast for one macOS release.

    appcast.py <version> <dmg> <download-url> <out.xml>

Signs the disk image with the EdDSA key in $SPARKLE_ED_PRIVATE_KEY (base64 of the 32-byte
seed; its public half is SUPublicEDKey in Info.plist) and writes a feed whose only item is
this release. The feed is uploaded to the release, so
https://github.com/panelab/smooly/releases/latest/download/appcast.xml always names the
newest version.
"""
import base64, os, sys
from email.utils import formatdate
from xml.sax.saxutils import escape
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

version, dmg, url, out = sys.argv[1:5]
seed = base64.b64decode(os.environ["SPARKLE_ED_PRIVATE_KEY"].strip())
key = Ed25519PrivateKey.from_private_bytes(seed[:32])
data = open(dmg, "rb").read()
sig = base64.b64encode(key.sign(data)).decode()
notes = f"https://github.com/panelab/smooly/releases/tag/v{version}"

xml = f"""<?xml version="1.0" encoding="utf-8"?>
<rss version="2.0" xmlns:sparkle="http://www.andymatuschak.org/xml-namespaces/sparkle">
  <channel>
    <title>smooly</title>
    <link>https://github.com/panelab/smooly</link>
    <item>
      <title>smooly {escape(version)}</title>
      <pubDate>{formatdate(usegmt=True)}</pubDate>
      <sparkle:version>{escape(version)}</sparkle:version>
      <sparkle:shortVersionString>{escape(version)}</sparkle:shortVersionString>
      <sparkle:minimumSystemVersion>12.0</sparkle:minimumSystemVersion>
      <sparkle:fullReleaseNotesLink>{escape(notes)}</sparkle:fullReleaseNotesLink>
      <enclosure url="{escape(url)}" length="{len(data)}" type="application/octet-stream" sparkle:edSignature="{sig}"/>
    </item>
  </channel>
</rss>
"""
open(out, "w").write(xml)
print(f"appcast for {version}: {len(data)} bytes, signed")
