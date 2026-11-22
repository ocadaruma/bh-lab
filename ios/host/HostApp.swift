// Minimal container app. Its job is to carry the .appex so iPad hosts can
// load it; installing + launching this app once is what registers the AU
// system-wide. A real dev-host UI (the iPad twin of tools/dev_host.mm) can
// replace the placeholder content later.
import SwiftUI

@main
struct BhLabHostApp: App {
    var body: some Scene {
        WindowGroup {
            VStack(spacing: 16) {
                Text("bh-lab")
                    .font(.largeTitle)
                Text("This app hosts the bh-lab Audio Unit (AUv3).\n\nLaunch it once, then add \"Mayh bh-lab\" in AUM, GarageBand, Cubasis, BeatMaker, Loopy Pro or Logic Pro.")
                    .multilineTextAlignment(.center)
                    .padding(.horizontal, 32)
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
        }
    }
}
