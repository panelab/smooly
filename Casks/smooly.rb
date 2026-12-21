cask "smooly" do
  version "0.6.23"
  sha256 "75ee5647159cb350a77e025e5859b2dd1180e19af083d0a263a4af795b3d6418"

  url "https://github.com/panelab/smooly/releases/download/v#{version}/smooly-#{version}-macos.dmg"
  name "smooly"
  desc "Smooth scrolling, button remapping and gestures for any mouse"
  homepage "https://github.com/panelab/smooly"

  livecheck do
    url :url
    strategy :github_latest
  end

  auto_updates true
  depends_on macos: :monterey

  app "smooly.app"

  # The app isn't notarized yet: without this, macOS refuses to open a download from brew.
  postflight_steps do
    run "/usr/bin/xattr", args: ["-dr", "com.apple.quarantine", "{{appdir}}/smooly.app"], must_succeed: false
  end

  uninstall quit:      "com.smooly.app",
            launchctl: "com.smooly.app"

  zap trash: [
    "~/.config/smooly",
    "~/Library/Caches/com.smooly.app",
    "~/Library/LaunchAgents/com.smooly.app.plist",
    "~/Library/Preferences/com.smooly.app.plist",
  ]

  caveats <<~EOS
    smooly needs Accessibility access to see and send mouse events:
      System Settings > Privacy & Security > Accessibility > smooly
  EOS
end
