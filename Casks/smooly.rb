cask "smooly" do
  version "0.6.1"
  sha256 "a401d16cba4b05f2354d80d4686b6c46f192d2192a8dacc500e58f8a6831115a"

  url "https://github.com/panelab/smooly/releases/download/v#{version}/smooly-#{version}-macos.dmg"
  name "smooly"
  desc "Smooth scrolling, button remapping and gestures for any mouse"
  homepage "https://github.com/panelab/smooly"

  livecheck do
    url :url
    strategy :github_latest
  end

  auto_updates true
  depends_on macos: ">= :monterey"

  app "smooly.app"

  # The app isn't notarized yet: without this, macOS refuses to open a download from brew.
  postflight do
    system_command "/usr/bin/xattr", args: ["-dr", "com.apple.quarantine", "#{appdir}/smooly.app"]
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
