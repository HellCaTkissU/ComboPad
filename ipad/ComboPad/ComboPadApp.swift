import SwiftUI
import UIKit

@main
struct ComboPadApp: App {
    @StateObject private var link = PCLink.shared
    @StateObject private var settings = AppSettings.shared
    @StateObject private var penState = PenState.shared
    @StateObject private var profiles = ProfileStore.shared

    var body: some Scene {
        WindowGroup {
            ContentView()
                .environmentObject(link)
                .environmentObject(settings)
                .environmentObject(penState)
                .environmentObject(profiles)
                .preferredColorScheme(.dark)
                .tint(Brand.accent)
                .onAppear {
                    // Пока приложение открыто, экран iPad не гаснет.
                    UIApplication.shared.isIdleTimerDisabled = true
                    if let demo = DemoScreen.name {
                        startDemo(demo)
                    } else {
                        link.start(allowWiFi: settings.allowWiFi, deviceName: UIDevice.current.name)
                    }
                }
        }
    }

    /// Снимки экранов в симуляторе: показное состояние, альбомная ориентация, без сети.
    private func startDemo(_ screen: String) {
        settings.onboardingDone = screen != "onboarding"
        settings.mode = screen == "monitor" ? .monitor : .tablet
        link.applyDemo(screen)
        if let scene = UIApplication.shared.connectedScenes.first as? UIWindowScene {
            scene.requestGeometryUpdate(.iOS(interfaceOrientations: .landscapeRight)) { _ in }
        }
    }
}
