import {copyFileSync, mkdirSync, writeFileSync} from "node:fs";
import {pages,origin,repo} from "./app/content.js";
mkdirSync("public",{recursive:true});
for(const file of ["social-preview.png","icon.svg"]) copyFileSync("../assets/"+file,"public/"+file);
const listing="# WinTray\n\n> Native Windows system tray library for Lua.\n\n## Documentation\n"+pages.map(p=>"- ["+p.name+"]("+origin+p.url+")").join("\n")+"\n";
writeFileSync("public/llms.txt",listing);
const full=listing+"\n"+pages.map(p=>"# "+p.title+"\n\n"+p.body).join("\n\n");
for(const f of ["llms-all.txt","llms-full.txt"])writeFileSync("public/"+f,full);
writeFileSync("public/sitemap.xml",'<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">'+["/",...pages.map(p=>p.url)].map(url=>"<url><loc>"+origin+url+"</loc></url>").join("")+"</urlset>\n");
writeFileSync("public/robots.txt","User-agent: *\nAllow: /\nSitemap: "+origin+"/sitemap.xml\n");
for(const slug of ["installation","api","embedding","releases"]){
 mkdirSync("public/"+slug,{recursive:true});
 const url=origin+"/docs/"+slug+"/";
 writeFileSync("public/"+slug+"/index.html",'<!doctype html><html lang="en"><head><title>WinTray documentation</title><link rel="canonical" href="'+url+'"><meta http-equiv="refresh" content="0; url='+url+'"></head><body><a href="'+url+'">Open documentation</a></body></html>');
}
