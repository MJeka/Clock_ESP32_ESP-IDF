# Changelog

**English** · [Русский](CHANGELOG.ru.md) · [Українська](CHANGELOG.uk.md) · [README](README.md)

## 0.2.1 (not released yet)

### Added
- Three languages: English, Russian and Ukrainian, both on the web page and on the clock screen. The language is switched with buttons on the page, open tabs change by themselves. A new language is added with one file.
- A password can be set for the web page. The password is optional.
- A forgotten web page password is reset by flashing the clock over USB.
- A default password for updates over Wi-Fi (`clockota`), if no other one is set. The previous password can be given right in the flashing command.
- README and changelog in three languages.

### Changed
- The clock's access point is now protected by a password, different for every clock. Before, anyone could connect to it.

### Fixed
- The screen no longer freezes while the clock is asking for the weather.
- If the web page of the clock does not start after an update, the clock returns to the previous firmware.
- On the home network, opening a page the clock does not have (for example `http://Clock-ESP32.local/test`) now shows the settings page. Before, the browser showed nothing.

### Removed
- Paths from the developer's computer and links nobody used were removed from the project files.

## 0.2.0

### Added
- A Wi-Fi icon showing the state of the network and the internet.
- The web page updates the alert and the weather by itself every 30 seconds.
- The network list on the web page can be refreshed without reloading the page.
- A description of the city database and the alerts.in.ua codes.

### Changed
- A new web interface: its own lists of cities and networks, brightness sliders, two columns on a wide screen.
- The square network indicator was replaced with the Wi-Fi icon: white, amber, or grey crossed out in red.
- The `-idf` ending was removed from the firmware version and new tags.
