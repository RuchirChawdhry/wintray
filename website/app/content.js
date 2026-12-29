import fs from "node:fs";
import path from "node:path";
export const repo = "https://github.com/RuchirChawdhry/wintray";
export const origin = "https://ruchirchawdhry.github.io/wintray";
const sections = {
  "Get started": [["wiki/Home", "Overview"], ["wiki/Installation", "Installation"]],
  "Reference": [["wiki/API", "Lua API"], ["wiki/Embedding", "Embedding"], ["docs/validation", "Validation matrix"], ["wiki/Releases", "Release notes"]],
};
export const pages = Object.values(sections).flat().map(([file,name]) => {
  const slug = file.split("/")[1].toLowerCase();
  const text = fs.readFileSync("../" + file + ".md", "utf8");
  return { file, slug, name, url: "/docs/" + slug + "/", title: text.match(/^# (.+)/m)[1],
    body: text.replace(/^[\s\S]*?^# .+$/m, "") };
});
export const tree = { name: "WinTray", children: Object.entries(sections).flatMap(([name,entries]) => [
  { type: "separator", name },
  ...pages.filter(p => entries.some(([file]) => file === p.file)).map(({name,url}) => ({type:"page",name,url}))
]) };
export function resolve(href) {
  const [link, hash] = href.split("#");
  if (!link) return href;
  const target = pages.find(p => link.toLowerCase() === p.slug || link.toLowerCase() === p.slug + ".md" ||
    link === repo + "/blob/main/" + p.file + ".md" || link.toLowerCase() === (repo + "/wiki/" + p.file.split("/")[1]).toLowerCase());
  if(target) return "/wintray" + target.url + (hash ? "#" + hash : "");
  if(link.startsWith("https://")) return href;
  return repo + "/blob/main/" + link.replace(/^\.\.\//,"") + (hash ? "#"+hash : "");
}
export function metadataFor(title,description,route) {
  const url=origin+route, image=origin+"/social-preview.png";
  return {title, description, alternates:{canonical:url,types:{"application/rss+xml":origin+"/feed.rss"}}, 
    openGraph:{title,description,url,images:[image],type:"website"}, twitter:{card:"summary_large_image",title,description,images:[image]}};
}
