# v0.30.4 integration

The release combines 28 approved branches. PR #181 remains separate. The preview supplied conflict resolutions, while the approved branch tips supplied the final ready mentions, emoji settings, navigation and replay controls.

- Check both version labels and the platform bridge against VERSION. The update notice and changelog navigation accept the bracketed release heading.
- Verify bottom-right notifications with chat open and closed, the seat menu, removal notices and moderator controls.
- Check the spectate countdown before opening the inline viewer. Match history stays in the Hub.
- Run Electron tests with concurrency 3. The viewer and toast tests now exercise the integrated behavior. Check mutation specs with LF input to avoid false failures from Windows line endings.
- Keep the release open until a fresh check confirms zero human matches and the release is approved.

Native checks cover joinable rematches while guests return and the Hard bot cost on TREASURE and ISLANDS. Candidate searches now stop early without changing the cost limits.

The Windows multi-configuration build places the SDL runtime beside the four app/server test executables. Verify all four launch after a clean build.
