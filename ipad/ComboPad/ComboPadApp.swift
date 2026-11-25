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
                .onAppear {
                    // Пока приложение открыто, экран iPad не гаснет.
                    UIApplication.shared.isIdleTimerDisabled = true
                    link.start(allowWiFi: settings.allowWiFi, deviceName: UIDevice.current.name)
                }
        }
    }
}
