#!/bin/bash
# Снимки экранов приложения в симуляторе iPad Pro 13" — проверить оформление без настоящего iPad.
# Запуск на Mac:  bash ipad/screens.sh   ->  ipad/screens/*.png
# Приложение запускается с «-ComboPadScreen имя»: показное состояние, без сети (см. DemoScreen).
set -euo pipefail
cd "$(dirname "$0")"
rm -rf build-sim screens
mkdir -p screens

xcodebuild \
    -project ComboPad.xcodeproj \
    -target ComboPad \
    -configuration Debug \
    -sdk iphonesimulator \
    SYMROOT="$PWD/build-sim" \
    CODE_SIGNING_ALLOWED=NO \
    build | grep -E "error|warning: |BUILD" || true
APP="build-sim/Debug-iphonesimulator/ComboPad.app"
if [ ! -d "$APP" ]; then
    echo "Сборка для симулятора не удалась"
    exit 1
fi

TYPE=$(xcrun simctl list devicetypes | grep -E "iPad Pro 13-inch" | tail -1 | sed -E 's/.*\((com\.apple[^)]*)\).*/\1/')
RUNTIME=$(xcrun simctl list runtimes | grep -E "^iOS" | grep -v unavailable | tail -1 | sed -E 's/.* - (com\.apple[^ ]*).*/\1/')
echo "Симулятор: $TYPE, $RUNTIME"
UDID=$(xcrun simctl create "ComboPad Screens" "$TYPE" "$RUNTIME")
xcrun simctl boot "$UDID"
xcrun simctl bootstatus "$UDID" -b > /dev/null
xcrun simctl status_bar "$UDID" override --time "9:41" --batteryState charged --batteryLevel 100 || true
xcrun simctl install "$UDID" "$APP"

# Каждый экран — на русском и на английском («-uiLanguage en»).
for lang in ru en; do
    for s in onboarding waiting pairing connected settings; do
        xcrun simctl terminate "$UDID" app.combopad.tablet > /dev/null 2>&1 || true
        xcrun simctl launch "$UDID" app.combopad.tablet -ComboPadScreen "$s" -uiLanguage "$lang" > /dev/null
        sleep 7
        xcrun simctl io "$UDID" screenshot "screens/$lang-$s.png" > /dev/null 2>&1
        echo "Снимок: $lang-$s"
    done
done

xcrun simctl shutdown "$UDID" || true
xcrun simctl delete "$UDID" || true
