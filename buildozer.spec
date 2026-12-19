[app]
title = Varmintz Remake
package.name = varmintz
package.domain = org.varmintz
source.dir = .
source.include_exts = py,wav
source.exclude_dirs = tests,bin,.buildozer
version = 1.0
requirements = python3,kivy==2.3.0
orientation = portrait
fullscreen = 1
android.api = 33
android.minapi = 21
android.archs = arm64-v8a, armeabi-v7a
android.allow_backup = True
android.accept_sdk_license = True

[buildozer]
log_level = 2
warn_on_root = 1
