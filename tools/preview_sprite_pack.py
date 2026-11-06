#!/usr/bin/env python3
"""Export a contact sheet and animated previews from the exact runtime package."""
import json
import struct
import zlib
from functools import lru_cache
from PIL import Image, ImageDraw, ImageOps
from build_smooth_imp import ROOT, wad_lumps
from build_sprite_pack import ENTRY, HEADER, recipes
from sprite_catalog import decode, states


def main():
    payload = (ROOT / "data/sprites.pak").read_bytes()
    _,count,size,*_ = HEADER.unpack_from(payload)
    entries = {key:(offset,packed) for key,offset,packed,_,_ in
               (ENTRY.unpack_from(payload,HEADER.size+i*size) for i in range(count))}
    manifest = json.loads((ROOT / "assets/sprite_pack/manifest.json").read_text())
    geometry = {g["sprite"]:g for g in manifest["groups"]}
    lumps = wad_lumps(ROOT / "data/doom.wad")
    pal = lumps["PLAYPAL"][:768]
    rs = {r["state"]:r for r in recipes(lumps)}
    source = (ROOT / "lib/ESP-DOOM/src/info.c").read_text()
    import re
    names = re.findall(r'"(\w{4})"',source.split("char *sprnames[] = {",1)[1].split("};",1)[0])
    ids = {name:i for i,name in enumerate(names)}
    output = ROOT / "assets/sprite_pack"

    @lru_cache(maxsize=128)
    def block(key):
        offset,packed=entries[key]
        return zlib.decompress(payload[offset:offset+packed])

    def frame(recipe, phase, view=0):
        view = view if recipe["directional"] else 0
        key = ids[recipe["sprite"]]<<24 | recipe["source"]<<16 | recipe["target"]<<8 | (view if view<=8 else 16-view)
        if key not in entries: return None
        raw = block(key)
        start = struct.unpack_from("<I",raw,phase*4)[0]
        image, (left,top) = decode(raw[start:],pal)
        if view > 8:
            left = image.width - 1 - left
            image = ImageOps.mirror(image)
        g = geometry[recipe["sprite"]]
        scale = g.get("texture_scale",1)
        size = tuple((v+scale-1)//scale for v in g["canvas"])
        origin = tuple(v//scale for v in g["origin"])
        canvas = Image.new("RGBA",size)
        canvas.alpha_composite(image,(origin[0]-left,origin[1]-top))
        return canvas

    # A moving sprite in each group, used to check all categories together.
    contact = Image.new("RGB",(10*160,7*150),(20,20,20))
    draw = ImageDraw.Draw(contact)
    for i,g in enumerate(manifest["groups"]):
        options=[r for r in rs.values() if r["sprite"]==g["sprite"]]
        recipe=next((r for r in options if r["source"]!=r["target"]),options[0])
        image=frame(recipe,8,1 if recipe["directional"] else 0)
        if image:
            image.thumbnail((144,116),Image.Resampling.NEAREST)
            x,y=i%10*160,i//10*150
            contact.paste(image,(x+(160-image.width)//2,y+124-image.height),image)
            draw.text((x+5,y+130),g["sprite"],fill=(220,220,220))
    contact.save(output / "contact-sheet.png")

    # Every used state, with real durations; skip weapon lower/raise loops and
    # duplicate visual states only when choosing a compact preview route.
    previews={}
    for name in [g["sprite"] for g in manifest["groups"]]:
        options=[r for r in rs.values() if r["sprite"]==name and r["tics"]>0]
        if not options: continue
        chosen=[]; seen=set()
        for r in options:
            if "DOWN" in r["name"] or r["name"].endswith("UP"):continue
            signature=(r["source"],r["target"],r["duration"])
            if signature in seen:continue
            seen.add(signature); chosen.append(r)
        images=[]
        for r in chosen:
            samples = max(1, (r["duration"] * 1000 + 699) // 700)
            for sample in range(samples):
                p = min(15, sample * 700 * 16 // (r["duration"] * 1000))
                sprite=frame(r,p,1 if r["directional"] else 0)
                if sprite is None: continue
                # Keep aspect ratio. Label on the preview, never in the asset.
                scale=min(3,220//sprite.width,180//sprite.height)
                if scale<1:
                    sprite.thumbnail((220,180),Image.Resampling.NEAREST)
                else:sprite=sprite.resize((sprite.width*scale,sprite.height*scale),Image.Resampling.NEAREST)
                canvas=Image.new("RGB",(256,220),(20,20,20))
                canvas.paste(sprite,((256-sprite.width)//2,200-sprite.height),sprite)
                ImageDraw.Draw(canvas).text((6,5),f"{name}: {r['name']}",fill=(190,190,190))
                images.append(canvas)
        if not images: continue
        dest=output/(name.lower()+".gif")
        images[0].save(dest,save_all=True,append_images=images[1:],duration=20,loop=0,disposal=1)
        previews[name]=dict(path=dest.name,frames=len(images))
        print(name,len(images),flush=True)
    (output / "previews.json").write_text(json.dumps(previews,indent=2)+"\n")
    print(output / "contact-sheet.png")


if __name__ == "__main__":main()
