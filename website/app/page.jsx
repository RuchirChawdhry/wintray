import Link from "next/link";
import { ArrowUpRight, ArrowRight, Menu, Terminal, Boxes } from "lucide-react";
import { repo, pages, origin } from "./content";
import { Code, Finder } from "./widgets";
const structured={"@context":"https://schema.org","@type":"SoftwareApplication","name":"WinTray","applicationCategory":"DeveloperApplication","operatingSystem":"Windows 11","softwareVersion":"0.01","url":origin+"/","downloadUrl":"https://luarocks.org/modules/ruchir/wintray","offers":{"@type":"Offer","price":"0","priceCurrency":"USD"}};
export default function Home(){
  return <main className="landing">
    <script type="application/ld+json" dangerouslySetInnerHTML={{__html:JSON.stringify(structured)}} />
    <nav><Link href="/" className="brand"><img src="/wintray/icon.svg" width="42" alt="" />WinTray</Link>
      <Finder index={pages}/><Link href="/docs/home/">Docs</Link><a href={repo}>GitHub <ArrowUpRight size={15}/></a></nav>
    <section className="hero"><div><small>WINDOWS / LUA + WIN32</small><h1>Native system tray.<br/><em>Written in Lua.</em></h1>
      <p>Add notification-area icons, tooltips, native menus and notifications to a Lua script or an embedded desktop application. No GUI framework or second Lua VM.</p>
      <div className="actions"><Link href="/docs/installation/">Get started <ArrowRight size={17}/></Link><Link href="/docs/api/">Lua API</Link></div>
      <Code>luarocks install wintray</Code></div>
      <div className="studio" style={{padding:20}}><img src="/wintray/social-preview.png" alt="WinTray system tray library branding" width="640" height="320" style={{width:"100%",borderRadius:12}}/><Code language="lua">{'local tray = assert(require("wintray").new{tooltip = "Hello Windows"})'}</Code></div></section>
    <section className="routes">{[[Menu,"Native menus","Build popup menus and handle events.","api"],[Terminal,"Installation","Install the LuaRocks source package.","installation"],[Boxes,"Embedding","Use the native module in your host runtime.","embedding"]].map(([Icon,title,description,slug])=><Link key={slug} href={"/docs/"+slug+"/"}><Icon size={23}/><h2>{title}</h2><p>{description}</p></Link>)}</section>
    <footer style={{padding:"36px 0",flexWrap:"wrap"}}><a href={repo+"/blob/main/LICENSE"}>MIT License</a><a href="https://luarocks.org/modules/ruchir/wintray">LuaRocks</a><a href="/wintray/sitemap.xml">Sitemap</a><a href="/wintray/robots.txt">Robots</a><a href="/wintray/llms.txt">LLMs</a><a href="/wintray/feed.rss">RSS</a></footer>
  </main>
}
