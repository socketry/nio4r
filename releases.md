# Releases

## Unreleased

Changes to the C extension:

  - Fix crash when a selector is closed by the block given to `select`, or by a signal handler. The block isn't called for any other monitors after the selector is closed.
  - Fix crash when using a monitor created by `NIO::Monitor.new`, by registering it with the selector.
  - Fix crash when changing the interests of a monitor after its selector is closed. This now raises `IOError`.
  - Fix memory leak when a selector is closed or garbage collected.
  - `NIO::ByteBuffer.new` raises `ArgumentError` if the capacity is negative.
  - Fix error message when `NIO::ByteBuffer#read_from` fails, which referred to a write.

Changes to the pure Ruby implementation:

  - Fix `NIO::ByteBuffer#get` losing data when a buffer is read in several parts.
  - `NIO::ByteBuffer#<<` measures strings in bytes rather than characters.
  - `NIO::ByteBuffer#position=` raises `ArgumentError` if the position exceeds the limit.
  - Add `NIO::ByteBuffer#size`.
  - `NIO::Monitor#add_interest` and `#remove_interest` raise `EOFError` if the monitor is closed.

Changes to the JRuby implementation:

  - Round timeouts up to the next millisecond, so that `select` doesn't return too early.

## v2.7.5

  - Fix specs when `OpenSSL::SSL::SSLContext#set_minmax_proto_version` isn't available.

## v2.7.4

  - Fix JRuby release.
  - Mark as ractor safe.

## v2.7.3

  - Improve release handling.

## v2.7.2

  - Modernize gem (list all authors, etc).
  - Drop official support for Ruby 2.4.
  - Fix JRuby release version.

## v2.7.1

  - Fix license specification.
  - Fix JRuby build warnings.

## v2.7.0

  - Convert NIO objects to TypedData API.

## v2.6.1

  - Don't update `io` which is subsequently stored. Retain the original.

## v2.6.0

  - Fix conversion loses int precision.
  - Avoid direct access to IO internals.
  - Resolve issue loading both nio and nio4r gems.

## v2.5.9 (2023-04-02)

https://github.com/socketry/nio4r/compare/v2.5.8..v2.5.9

## v2.5.8 (2021-08-03)

  - [\#276](https://github.com/socketry/nio4r/pull/276)
    Fix missing return statement in function returning non-void (issue [\#275](https://github.com/socketry/nio4r/pull/275))
    ([@ioquatix](https://github.com/ioquatix))
  - Remove `guard-rspec` from development dependencies ([@ioquatix](https://github.com/ioquatix))

## v2.5.7 (2021-03-04)

  - [\#267](https://github.com/socketry/nio4r/pull/267)
    Don't try to link universal extension
    ([@ioquatix](https://github.com/ioquatix))

## v2.5.6 (2021-03-04)

  - [\#268](https://github.com/socketry/nio4r/pull/268)
    Prefer kqueue when on OSX \>= v10.12.2
    ([@jcmfernandes](https://github.com/jcmfernandes))

## v2.5.5 (2021-02-05)

  - [\#256](https://github.com/socketry/nio4r/pull/256)
    Use libev 4.33, featuring experimental `io_uring` support.
    ([@jcmfernandes](https://github.com/jcmfernandes))

  - [\#260](https://github.com/socketry/nio4r/pull/260)
    Workaround for ARM-based macOS Ruby: Use pure Ruby for M1, since the native extension is crashing on M1 (arm64).
    ([@jasl](https://github.com/jasl))

  - [\#252](https://github.com/socketry/nio4r/pull/252)
    JRuby: Fix javac -Xlint warnings
    ([@headius](https://github.com/headius))

## v2.5.4 (2020-09-16)

  - [\#251](https://github.com/socketry/nio4r/issues/251)
    Intermittent SEGV during GC.
    ([@boazsegev](https://github.com/boazsegev))

## v2.5.3 (2020-09-07)

  - [\#241](https://github.com/socketry/nio4r/issues/241)
    Possible bug with Ruby \>= 2.7.0 and `GC.compact`.
    ([@boazsegev](https://github.com/boazsegev))

## v2.5.2 (2019-09-24)

  - [\#220](https://github.com/socketry/nio4r/issues/220)
    Update to libev-4.27 & fix assorted warnings.
    ([@ioquatix](https://github.com/ioquatix))

  - [\#225](https://github.com/socketry/nio4r/issues/225)
    Avoid need for linux headers.
    ([@ioquatix](https://github.com/ioquatix))

## v2.4.0 (2019-07-07)

  - [\#211](https://github.com/socketry/nio4r/pull/211)
    Enable KQUEUE on macOS 10.14+.
    ([@ioquatix](https://github.com/ioquatix))

  - Bump minimum supported Ruby to 2.3.
    ([@ioquatix](https://github.com/ioquatix))

  - Assorted fixes for TruffleRuby & JRuby.
    ([@eregon](https://github.com/eregon), [@olleolleolle](https://github.com/olleolleolle))
    Possible bug with Ruby \>= 2.7.0 and `GC.compact`

  - Update libev to v4.25.
    ([@ioquatix](https://github.com/ioquatix))

  - Bind to ephemeral (port 0) for more reliable specs.
    ([@ioquatix](https://github.com/ioquatix))

  - Improve handling of SSL sockets and related specs.
    ([@MSP-Greg](https://github.com/MSP-Greg))

## v2.3.1 (2018-05-03)

  - [\#188](https://github.com/socketry/nio4r/pull/188)
    Fix remove interests
    ([@ioquatix](https://github.com/ioquatix))

## v2.3.0 (2018-03-15)

  - [\#183](https://github.com/socketry/nio4r/pull/183)
    Allow `Monitor#interests` to be nil
    ([@ioquatix](https://github.com/ioquatix))

## v2.2.0 (2017-12-27)

  - [\#151](https://github.com/socketry/nio4r/pull/151)
    `NIO::Selector`: Support for enumerating and configuring backend
    ([@tarcieri](https://github.com/tarcieri))

  - [\#153](https://github.com/socketry/nio4r/pull/153)
    Fix builds on Windows
    ([@unak](https://github.com/unak))

  - [\#157](https://github.com/socketry/nio4r/pull/157)
    Windows / MinGW test failure - fix spec\_helper.rb
    ([@MSP-Greg](https://github.com/MSP-Greg))

  - [\#162](https://github.com/socketry/nio4r/pull/162)
    Don't build the C extension on Windows
    ([@larskanis](https://github.com/larskanis))

  - [\#164](https://github.com/socketry/nio4r/pull/164)
    Fix NIO::ByteBuffer leak
    ([@HoneyryderChuck](https://github.com/HoneyryderChuck))

  - [\#170](https://github.com/socketry/nio4r/pull/170)
    Avoid CancelledKeyExceptions on JRuby
    ([@HoneyryderChuck](https://github.com/HoneyryderChuck))

  - [\#177](https://github.com/socketry/nio4r/pull/177)
    Fix `NIO::ByteBuffer` string conversions on JRuby
    ([@tarcieri](https://github.com/tarcieri))

  - [\#179](https://github.com/socketry/nio4r/pull/179)
    Fix argument error when running on ruby 2.5.0
    ([@tompng](https://github.com/tompng))

  - [\#180](https://github.com/socketry/nio4r/pull/180)
    ext/nio4r/extconf.rb: check for port\_event\_t in port.h (fixes \#178)
    ([@tarcieri](https://github.com/tarcieri))

## v2.1.0 (2017-05-28)

  - [\#130](https://github.com/socketry/nio4r/pull/130)
    Add -fno-strict-aliasing flag when compiling C ext.
    ([@junaruga](https://github.com/junaruga))

  - [\#146](https://github.com/socketry/nio4r/pull/146)
    Use non-blocking select when a timeout of 0 is given.
    ([@tarcieri](https://github.com/tarcieri))

  - [\#147](https://github.com/socketry/nio4r/pull/147)
    Update to libev 4.24.
    ([@tarcieri](https://github.com/tarcieri))

  - [\#148](https://github.com/socketry/nio4r/pull/148)
    Switch to the libev 4 API internally.
    ([@tarcieri](https://github.com/tarcieri))

## v2.0.0 (2016-12-28)

  - [\#53](https://github.com/socketry/nio4r/pull/53)
    Limit lock scope to prevent recursive locking.
    ([@johnnyt](https://github.com/johnnyt))

  - [\#95](https://github.com/socketry/nio4r/pull/95)
    NIO::ByteBuffer Google Summer of Code project.
    ([@UpeksheJay](https://github.com/UpeksheJay), [@tarcieri](https://github.com/tarcieri))

  - [\#111](https://github.com/socketry/nio4r/pull/111)
    NIO::Selector\#backend introspection support.
    ([@tarcieri](https://github.com/tarcieri))

  - [\#112](https://github.com/socketry/nio4r/pull/112)
    Upgrade to libev 4.23.
    ([@tarcieri](https://github.com/tarcieri))

  - [\#119](https://github.com/socketry/nio4r/pull/119)
    Disambiguate wakeup vs timeout (fixes \#63, \#66).
    ([@tarcieri](https://github.com/tarcieri))

  - [\#124](https://github.com/socketry/nio4r/pull/124)
    Monitor interests API improvements.
    ([@tarcieri](https://github.com/tarcieri))

  - Drop Ruby 2.0 and 2.1 support, require Ruby 2.2.2+.
    ([@tarcieri](https://github.com/tarcieri))

## v1.2.1 (2016-01-31)

  - Fix bug in the JRuby backend which cases indefinite blocking when small
    timeout values are passed to the selector

## v1.2.0 (2015-12-22)

  - Add NIO::Monitor\#interests= API for changing interests. Contributed by
    Upekshe Jayasekera as a Google Summer of Code project.
  - Update to libev 4.22

## v1.1.1 (2015-07-17)

  - Update to libev 4.20
  - Fall back to io.h if unistd.h is not found
  - RSpec updates
  - RuboCop

## v1.1.0 (2015-01-10)

  - Update to libev 4.19
  - Do not call ev\_io\_stop on monitors if the loop is already closed

## v1.0.1 (2014-09-01)

  - Fix C compiler warnings
  - Eliminate Ruby warnings about @lock\_holder
  - Windows improvements
  - Better support for Ruby 2.1
  - Automatically require 'set'
  - Update to RSpec 3

## v1.0.0 (2014-01-14)

  - Have Selector\#register obtain the actual IO from a Monitor object
    because Monitor\#initialize might convert it.
  - Drop 1.8 support

## v0.5.0 (2013-08-06)

  - Fix segv when attempting to register to a closed selector
  - Fix Windows support on Ruby 2.0.0
  - Upgrade to libev 4.15

## v0.4.6 (2013-05-27)

  - Fix for JRuby on Windows

## v0.4.5

  - Fix botched gem release

## v0.4.4

  - Fix return values for Selector\_synchronize and Selector\_unlock

## v0.4.3

  - REALLY have thread synchronization when closing selectors ;)

## v0.4.2

  - Attempt to work around packaging problems with bundler-api o\_O

## v0.4.1

  - Thread synchronization when closing selectors

## v0.4.0

  - OpenSSL::SSL::SSLSocket support

## v0.3.3

  - NIO::Selector\#select\_each removed
  - Remove event buffer
  - Patch GIL unlock directly into libev
  - Re-release since 0.3.2 was botched :(

## v0.3.1

  - Prevent CancelledKeyExceptions on JRuby

## v0.3.0

  - NIO::Selector\#select now takes a block and behaves like select\_each
  - NIO::Selector\#select\_each is now deprecated and will be removed
  - Closing monitors detaches them from their selector
  - Java extension for JRuby
  - Upgrade to libev 4.11
  - Bugfixes for zero/negative select timeouts
  - Handle OP\_CONNECT properly on JRuby

## v0.2.2

  - Raise IOError if asked to wake up a closed selector

## v0.2.1

  - Implement wakeup mechanism using raw pipes instead of ev\_async, since
    ev\_async likes to cause segvs when used across threads (despite claims
    in the documentation to the contrary)

## v0.2.0

  - NIO::Monitor\#readiness API to query readiness, along with \#readable? and
    \#writable? helper methods
  - NIO::Selector\#select\_each API which avoids memory allocations if possible
  - Bugfixes for the JRuby implementation

## v0.1.0

  - Initial release. Merry Christmas\!
