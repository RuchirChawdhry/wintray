import {readFileSync,existsSync} from "node:fs";
import assert from "node:assert/strict";
import {pages,origin} from "./app/content.js";
for(const url of ["/",...pages.map(p=>p.url)]) {
 const html=readFileSync("out"+url+"index.html","utf8");
 for(const term of ["description","og:title","og:image","twitter:card","application/ld+json",origin+url]) assert(html.includes(term),url+" missing "+term);
 assert(html.includes('rel="canonical"'),url+" missing canonical");
}
for(const file of ["llms.txt","llms-all.txt","llms-full.txt","robots.txt","sitemap.xml","social-preview.png","icon.svg"])assert(existsSync("out/"+file),file);
for(const file of ["feed.rss","pinterest.rss"])if(process.env.CI==="true")assert(existsSync("out/"+file),file);
assert.equal(readFileSync("out/llms-all.txt","utf8"),readFileSync("out/llms-full.txt","utf8"));
console.log("Verified Fumadocs pages, metadata and discovery files.");
