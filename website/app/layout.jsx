import { RootProvider } from "fumadocs-ui/provider/next";
import { metadataFor } from "./content";
import "./style.css";
export const metadata = {
  ...metadataFor("WinTray — Native Windows system tray for Lua", "Create notification-area icons, menus, tooltips and notifications using Lua and native Win32.", "/"),
  icons:{icon:"/wintray/icon.svg"}
};
export default function Layout({children}) {
  return <html lang="en" className="dark" style={{colorScheme:"dark"}}><body>
    <RootProvider theme={{enabled:false}} search={{enabled:false}}>{children}</RootProvider>
  </body></html>;
}
