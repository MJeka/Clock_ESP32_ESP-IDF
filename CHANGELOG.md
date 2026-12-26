# Changelog

**English** · [Русский](CHANGELOG.ru.md) · [Українська](CHANGELOG.uk.md) · [README](README.md)

## 0.2.1 (not released yet)

### Added
- Three languages for the web page and the clock screen: English, Russian and Ukrainian, switched on the page. A new language is added with one file. Open tabs switch to the new language by themselves, and the city name is shown in the chosen language.
- An optional password for the web page, with its own login page. Flashing over USB resets it.
- A default password for updates over Wi-Fi (`clockota`), used when none is set in `secrets.h`; the `--password` option of `ota_upload.py`.
- The `-dirty` ending in the version of a firmware built from uncommitted changes.
- README and changelog in three languages.

### Changed
- The access point is now protected by a password, different for every clock (it used to be open).
- The weather is requested in a separate task.

### Fixed
- The screen no longer freezes while the weather is being requested.
- The new firmware is confirmed only if the web server has started, otherwise the previous one comes back.
- On the home network an unknown address now leads to the settings page, not to `192.168.4.1`.

### Removed
- Unused links in `version.json`.
- Absolute paths of the developer's computer in the font files and the SquareLine project.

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
