# Making a release

`port/release/build.sh` builds the Linux and Windows release archives in Docker. The build needs no disc or game data.

The matchmaking service uses `PORT_RELEASE` from `port/src/port_release.h` to distinguish compatible releases. Raise it when the matchmaking protocol or lobby compatibility changes. The service's `MIN_RELEASE` setting can reject builds older than the minimum supported release.

The only release secret used by the build is `BT3_BUILD_KEY`, which signs matchmaking requests (see `port/matchmaking/README.md`).