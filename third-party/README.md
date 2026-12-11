# Plugin SDK

`platforms/stage-dependencies.sh` stages public VPX plugin headers and nlohmann JSON
into ignored `include/`. Pass a local VPX checkout to `build-standalone.sh` to use
that installation's SDK. `include/revisions.txt` records the actual VPX commit.
No standalone PinMAME headers or libraries are required.

[PicoSHA2](https://github.com/okdshin/PicoSHA2/tree/161cb3fc4170fa7a3eca9e582cebd27cc4d1fe29)
is vendored under `picosha2/` under its MIT license for portable file hashing.
