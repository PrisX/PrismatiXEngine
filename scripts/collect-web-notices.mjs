// Copies the original license texts of the Web Player's browser runtime
// dependencies, found through a Web Player build's CMakeCache.txt.
//
// The renderer-independent dependencies go to <destination>/Notices. SDL
// (which differs between the WebGL2 and WebGPU builds) and, for the WebGPU
// build, Dawn's emdawnwebgpu bindings go to <renderer destination>/Notices.
// Used by scripts/build-wasm-player.mjs.
import {readFile,writeFile,mkdir,copyFile,readdir} from 'node:fs/promises';
import {dirname,join,resolve} from 'node:path';
import {fileURLToPath,pathToFileURL} from 'node:url';

const root=resolve(fileURLToPath(new URL('..',import.meta.url)));

async function buildCache(build){
  return new Map((await readFile(join(build,'CMakeCache.txt'),'utf8')).split(/\r?\n/u)
    .flatMap(line=>{const match=/^([^#/:][^:=]*):[^=]*=(.*)$/u.exec(line);return match?[[match[1],match[2]]]:[]}));
}
async function copyNotices(destination,components){
  const files=[];
  for(const [name,directory,licenses] of components){
    await mkdir(join(destination,'Notices',name),{recursive:true});
    for(const license of licenses){
      const output=`Notices/${name}/${license.replaceAll('/','-')}`;
      await copyFile(join(directory,license),join(destination,output));files.push(output);
    }
  }
  return files;
}

/** Emscripten's own licence and those of the musl libc, libc++, libc++abi, libunwind and compiler-rt it links. */
export function emscriptenRuntime(cache){
  const toolchain=cache.get('CMAKE_TOOLCHAIN_FILE');
  if(!toolchain)throw new Error('Missing CMAKE_TOOLCHAIN_FILE (the Emscripten toolchain) in CMakeCache.txt');
  const emscripten=resolve(dirname(toolchain),'../../..');
  return [
    ['Emscripten',emscripten,['LICENSE']],
    ['musl',join(emscripten,'system/lib/libc/musl'),['COPYRIGHT']],
    ['libcxx',join(emscripten,'system/lib/libcxx'),['LICENSE.TXT']],
    ['libcxxabi',join(emscripten,'system/lib/libcxxabi'),['LICENSE.TXT']],
    ['libunwind',join(emscripten,'system/lib/libunwind'),['LICENSE.TXT']],
    ['compiler-rt',join(emscripten,'system/lib/compiler-rt'),['LICENSE.TXT']],
  ];
}

/**
 * The libraries the Web build fetched (FetchContent's `<name>_SOURCE_DIR`
 * entries) and the notices collected for them must match: a dependency
 * added to the build without a notice, or a notice left for one removed,
 * stops the package.
 */
export const webNoticeSources=new Map([
  ['SDL3_image','SDL_image'],['SDL3_ttf','SDL_ttf'],['SDL3_mixer','SDL_mixer'],['freetype','FreeType'],
  ['harfbuzz','HarfBuzz'],['libpng','libpng'],['zlib','zlib'],['WebP','WebP'],['Opus','Opus'],
  ['OpusFile','OpusFile'],['libogg','Ogg'],['quickjs','QuickJS-NG'],['nlohmann_json','nlohmann-json'],
  ['spdlog','spdlog'],['utf8proc','utf8proc'],['Mbed TLS','Mbed-TLS'],['zstd','Zstandard'],['libzstd','Zstandard'],
  ['SDL3','SDL'],
]);
/** Fetched sources that carry no code into the game (build tools, test data). */
export const webBuildOnlySources=new Set([]);
export function checkWebNoticeCoverage(cache){
  const fetched=[...cache.keys()].filter(key=>key.endsWith('_SOURCE_DIR')&&!key.startsWith('CMAKE_'))
    .map(key=>key.slice(0,-'_SOURCE_DIR'.length))
    .filter(name=>!webBuildOnlySources.has(name)&&!/^(?:PrismatiX|prismatix_?engine)$/iu.test(name));
  const missing=fetched.filter(name=>!webNoticeSources.has(name));
  if(missing.length>0)throw new Error(`The Web build fetched ${missing.join(', ')} but collect-web-notices.mjs has no notice for it`);
  const stale=[...webNoticeSources.keys()].filter(name=>!fetched.includes(name));
  if(stale.length>0)throw new Error(`collect-web-notices.mjs lists a notice for ${stale.join(', ')}, which the Web build does not fetch`);
}

/**
 * The notices of third-party code bundled inside a Web component
 * (cmake/bundled-notices/bundled-notices.json, which the native runtime's
 * notices read too): [component, file] pairs, a file under cmake/bundled-notices.
 */
export async function webBundledNotices(){
  const data=JSON.parse(await readFile(join(root,'cmake/bundled-notices/bundled-notices.json'),'utf8'));
  if(data.format!=='PrismatiXBundledNotices'||!Array.isArray(data.notices))throw new Error('cmake/bundled-notices/bundled-notices.json is not a bundled-notices list');
  return data.notices.flatMap(({file,web})=>(web??[]).map(component=>[component,file]));
}
async function copyBundledNotices(destination,components){
  const files=[],known=new Set(components.map(([name])=>name)),renderer=known.has('SDL');
  for(const [component,file] of await webBundledNotices()){
    // SDL's notices belong to each renderer's build (collectRendererNotices),
    // everything else to the shared notices.
    if((component==='SDL')!==renderer)continue;
    if(!known.has(component))throw new Error(`bundled-notices.json names Web component ${component}, which collect-web-notices.mjs does not collect`);
    const output=`Notices/${component}/${file}`;
    await mkdir(join(destination,'Notices',component),{recursive:true});
    await copyFile(join(root,'cmake/bundled-notices',file),join(destination,output));files.push(output);
  }
  return files;
}
/** Every Web component a bundled notice names is one the Web build collects. */
export async function checkWebBundledNotices(){
  const collected=new Set([...webNoticeSources.values(),'libunibreak','FriBidi']);
  const unknown=(await webBundledNotices()).filter(([component])=>!collected.has(component));
  if(unknown.length>0)throw new Error(`bundled-notices.json names Web components the build does not collect: ${unknown.map(([c,f])=>`${c} (${f})`).join(', ')}`);
}
/**
 * SDL_image decodes JPEG with stb_image (public domain or MIT-0, no notice)
 * unless SDLIMAGE_BACKEND_STB is off: only then is the IJG's libjpeg linked,
 * with its licence and its credit sentence.
 */
export function webUsesLibjpeg(cache){
  return cache.get('SDLIMAGE_JPG')==='ON'&&cache.get('SDLIMAGE_BACKEND_STB')==='OFF';
}

/** Notices shared by both renderers; returns paths relative to destination. */
export async function collectSharedNotices(build,destination){
  build=resolve(build);destination=resolve(destination);
  const cache=await buildCache(build);
  const source=name=>{
    const directory=cache.get(`${name}_SOURCE_DIR`);
    if(!directory)throw new Error(`Missing ${name} dependency source in CMakeCache.txt`);
    return directory;
  };
  const libjpeg=webUsesLibjpeg(cache);
  const components=[
    ['SDL_image',source('SDL3_image'),['LICENSE.txt']],
    ['SDL_ttf',source('SDL3_ttf'),['LICENSE.txt']],
    ['SDL_mixer',source('SDL3_mixer'),['LICENSE.txt']],
    ['FreeType',source('freetype'),['docs/FTL.TXT']],
    ['HarfBuzz',source('harfbuzz'),['COPYING']],
    ['libpng',source('libpng'),['LICENSE']],
    ['zlib',source('zlib'),['LICENSE']],
    ...libjpeg?[['IJG-JPEG',join(source('SDL3_image'),'external/jpeg'),['COPYING']]]:[],
    ['WebP',source('WebP'),['COPYING','PATENTS']],
    ['Opus',source('Opus'),['COPYING']],
    ['OpusFile',source('OpusFile'),['COPYING']],
    ['Ogg',source('libogg'),['COPYING']],
    ['dr-libs',join(source('SDL3_mixer'),'src/dr_libs'),['LICENSE']],
    ['stb-vorbis',join(source('SDL3_mixer'),'src/stb_vorbis'),['stb_vorbis.h']],
    ['QuickJS-NG',source('quickjs'),['LICENSE']],
    ['nlohmann-json',source('nlohmann_json'),['LICENSE.MIT']],
    ['spdlog',source('spdlog'),['LICENSE']],
    ['utf8proc',source('utf8proc'),['LICENSE.md']],
    ['Mbed-TLS',source('Mbed TLS'),['LICENSE']],
    ['Zstandard',resolve(source('zstd'),'../..'),['LICENSE']],
    ['libunibreak',join(build,'_deps/prismatix_unibreak_source-src'),['LICENCE']],
    ['FriBidi',join(build,'wasm-deps/fribidi-build/src/prismatix_fribidi_external'),['COPYING']],
    // The C and C++ runtime Emscripten links into the module.
    ...emscriptenRuntime(cache),
  ];
  const files=[...await copyNotices(destination,components),...await copyBundledNotices(destination,components)];
  // Every library the build fetched has a notice here, and every notice a library.
  checkWebNoticeCoverage(cache);
  for(const name of ['LICENSE','THIRD_PARTY_NOTICES.md']){
    const output=`Notices/${name}`;await copyFile(join(root,name),join(destination,output));files.push(output);
  }
  // FriBidi (LGPL-2.1) is compiled into the WebAssembly module: its exact
  // source ships beside it (FriBidiSource.tar.gz) and the engine's source
  // (RuntimeSource.tar.gz) relinks it, as LGPL 2.1 section 6 asks.
  await writeFile(join(destination,'Notices/LGPL-SOURCE.txt'),
    'LGPL library in this game: FriBidi 1.0.16\n'+
    '=========================================\n\n'+
    'The Web runtime links FriBidi into prismatix-player.wasm. Its licence is FriBidi/COPYING\n'+
    'among these notices. Its complete source is FriBidiSource.tar.gz at the root of this Web\n'+
    'export (next to index.html; upstream: https://github.com/fribidi/fribidi/releases/tag/v1.0.16).\n'+
    'RuntimeSource.tar.gz, next to it, holds the engine source and the build script\n'+
    '(scripts/build-wasm-player.mjs) that link it: build FriBidi from your changed source,\n'+
    'run the script against it and replace prismatix-player.mjs and prismatix-player.wasm.\n\n'+
    'Written offer: for at least three years after this engine version was released, Owen Liu\n'+
    '(the PrismatiX project, https://github.com/PrisX/PrismatiXEngine/issues) gives anyone who asks\n'+
    'a copy of the complete corresponding source, for no more than the cost of making the copy.\n');
  files.push('Notices/LGPL-SOURCE.txt');
  await writeFile(join(destination,'Notices/NOTICE.txt'),
    'This game runs on the PrismatiX engine, Copyright (c) 2026 Owen Liu, under the MIT licence (LICENSE).\n'+
    'Each library it ships has its licence, and the notices of code it includes from others, under Notices/<library>/.\n\n'+
    'Portions of this software are copyright (c) 2026 The FreeType Project (https://freetype.org). All rights reserved.\n'+
    (libjpeg?'This software is based in part on the work of the Independent JPEG Group.\n':'')+'\n'+
    'Video and audio codecs (for example H.264 and AAC) may be covered by patents in some countries; '+
    'licensing them for a game that uses them is the game author\'s responsibility.\n');
  files.push('Notices/NOTICE.txt');
  await writeFile(join(destination,'Notices/WEB-RUNTIME.txt'),
    'This Web runtime uses the source-built browser dependencies recorded in CMakeCache.txt.\n'+
    'Build and relink from the accompanying PrismatiXEngine source and scripts/build-wasm-player.mjs.\n'+
    'The WebGL2 renderer uses SDL 3.4.10 (https://github.com/libsdl-org/SDL).\n'+
    'The experimental WebGPU renderer uses the SDL WebGPU backend proposed in\n'+
    'https://github.com/libsdl-org/SDL/pull/16020, built from\n'+
    'https://github.com/TheeStickmahn/SDL_wgpu at a pinned commit, and Dawn\'s\n'+
    'emdawnwebgpu bindings (https://github.com/google/dawn).\n'+
    'FriBidi 1.0.16 source: https://github.com/fribidi/fribidi/releases/tag/v1.0.16\n'+
    'PrismatiXEngine source: https://github.com/PrisX/PrismatiXEngine\n'+
    'Naga and SPIRV-Cross are export-time host tools, not browser runtime modules.\n');
  files.push('Notices/WEB-RUNTIME.txt');
  return files;
}

/**
 * Notices of one renderer's build (SDL, and Dawn for WebGPU); returns paths
 * relative to destination. dawnPackage is the unpacked emdawnwebgpu_pkg.
 */
export async function collectRendererNotices(build,destination,{dawnPackage}={}){
  build=resolve(build);destination=resolve(destination);
  const cache=await buildCache(build);
  const sdl=cache.get('SDL3_SOURCE_DIR');
  if(!sdl)throw new Error('Missing SDL3 dependency source in CMakeCache.txt');
  const components=[['SDL',sdl,['LICENSE.txt']]];
  if(dawnPackage)components.push(['Dawn',join(dawnPackage,'webgpu/src'),['LICENSE']]);
  return [...await copyNotices(destination,components),...await copyBundledNotices(destination,components)];
}

/**
 * Host tool notices: every Cargo registry crate's license text (the naga-cli
 * installation) and SPIRV-Cross's copyright, into <destination>/ToolNotices.
 */
export async function collectToolNotices(destination,{cargoRegistry,spirvCrossCopyright}){
  destination=resolve(destination);
  if(cargoRegistry){
    const registry=resolve(cargoRegistry);
    for(const index of await readdir(registry,{withFileTypes:true}))if(index.isDirectory()){
      for(const crate of await readdir(join(registry,index.name),{withFileTypes:true}))if(crate.isDirectory()){
        const directory=join(registry,index.name,crate.name);
        for(const file of await readdir(directory))if(/^(?:LICENSE|COPYING|NOTICE)(?:[.-].*)?$/iu.test(file)){
          await mkdir(join(destination,'ToolNotices',crate.name),{recursive:true});
          await copyFile(join(directory,file),join(destination,'ToolNotices',crate.name,file));
        }
      }
    }
  }
  if(spirvCrossCopyright){
    await mkdir(join(destination,'ToolNotices'),{recursive:true});
    await copyFile(spirvCrossCopyright,join(destination,'ToolNotices/spirv-cross.txt'));
  }
}

// node scripts/collect-web-notices.mjs <build-dir> <destination>
if(import.meta.url===pathToFileURL(process.argv[1]??'').href){
  const [build,destination]=process.argv.slice(2);
  if(!build||!destination)throw new Error('Usage: collect-web-notices.mjs <build-dir> <destination>');
  console.log(JSON.stringify([...await collectSharedNotices(build,destination),
    ...await collectRendererNotices(build,destination)]));
}
