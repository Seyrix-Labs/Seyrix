#!/usr/bin/env python3
"""Generate Aero's small, trusted, antialiased native icon resources."""
from pathlib import Path

from PIL import Image, ImageDraw


SIZE = 24
SUPERSAMPLE = 4
PIXELS = SIZE * SUPERSAMPLE


def background(top: tuple[int, int, int], bottom: tuple[int, int, int]) -> Image.Image:
    image = Image.new('RGBA', (PIXELS, PIXELS), (0, 0, 0, 0))
    draw = ImageDraw.Draw(image)
    for y in range(PIXELS):
        mix = y / (PIXELS - 1)
        color = tuple(round(a * (1 - mix) + b * mix) for a, b in zip(top, bottom))
        draw.line((0, y, PIXELS, y), fill=(*color, 255))
    mask = Image.new('L', image.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((1, 1, PIXELS - 2, PIXELS - 2), radius=22, fill=255)
    image.putalpha(mask)
    return image


def make_icons() -> list[Image.Image]:
    icons = [background((34, 99, 190), (73, 166, 205)),
             background((224, 95, 81), (239, 157, 74)),
             background((34, 52, 83), (45, 107, 159))]
    draw = [ImageDraw.Draw(icon) for icon in icons]

    # Launcher: a small four-pane Seyrix mark.
    for x, y, color in ((25, 25, (111, 201, 232, 255)), (51, 25, (255, 255, 255, 255)),
                        (25, 51, (255, 255, 255, 255)), (51, 51, (132, 171, 255, 255))):
        draw[0].rounded_rectangle((x, y, x + 19, y + 19), radius=6, fill=color)

    # Aero One: a crisp app window with three traffic lights and a two-column view.
    draw[1].rounded_rectangle((18, 19, 78, 77), radius=9, fill=(248, 251, 255, 255))
    draw[1].rounded_rectangle((18, 19, 78, 38), radius=9, fill=(238, 244, 250, 255))
    draw[1].rectangle((18, 30, 78, 38), fill=(238, 244, 250, 255))
    for x, color in ((27, (239, 91, 86, 255)), (38, (246, 190, 72, 255)), (49, (75, 185, 125, 255))):
        draw[1].ellipse((x, 25, x + 6, 31), fill=color)
    draw[1].rounded_rectangle((25, 46, 45, 69), radius=4, fill=(88, 155, 221, 255))
    draw[1].rounded_rectangle((51, 46, 71, 51), radius=2, fill=(177, 197, 219, 255))
    draw[1].rounded_rectangle((51, 57, 69, 61), radius=2, fill=(204, 215, 229, 255))
    draw[1].rounded_rectangle((51, 66, 65, 70), radius=2, fill=(204, 215, 229, 255))

    # Aero Two: layered document cards with a bold Seyrix blue corner mark.
    draw[2].rounded_rectangle((24, 20, 68, 73), radius=7, fill=(255, 250, 243, 255))
    draw[2].rounded_rectangle((31, 27, 73, 79), radius=7, fill=(255, 255, 255, 255))
    draw[2].line((40, 43, 64, 43), fill=(199, 211, 226, 255), width=4)
    draw[2].line((40, 53, 64, 53), fill=(199, 211, 226, 255), width=4)
    draw[2].line((40, 63, 57, 63), fill=(199, 211, 226, 255), width=4)
    draw[2].ellipse((54, 57, 78, 81), fill=(77, 163, 220, 255))
    draw[2].polygon(((66, 61), (70, 70), (62, 68)), fill=(255, 255, 255, 255))

    return [icon.resize((SIZE, SIZE), Image.Resampling.LANCZOS) for icon in icons]


def main() -> None:
    output = Path(__file__).resolve().parents[1] / 'userland/aero/icons.c'
    icons = make_icons()
    with output.open('w', encoding='ascii', newline='\n') as file:
        file.write('#include "icons.h"\n\n')
        for index, image in enumerate(icons):
            values = []
            raw_pixels = image.tobytes()
            for offset in range(0, len(raw_pixels), 4):
                red, green, blue, alpha = raw_pixels[offset:offset + 4]
                values.append((alpha << 24) | (red << 16) | (green << 8) | blue)
            file.write(f'static const uint32_t icon_{index}[AERO_ICON_SOURCE_WIDTH*AERO_ICON_SOURCE_HEIGHT]={{\n')
            for offset in range(0, len(values), 8):
                row = ', '.join(f'0x{value:08x}u' for value in values[offset:offset + 8])
                file.write(f'    {row},\n')
            file.write('};\n\n')
        file.write('static const struct aero_icon icons[AERO_ICON_COUNT]={\n')
        for index in range(3):
            file.write(f'    {{AERO_ICON_SOURCE_WIDTH,AERO_ICON_SOURCE_HEIGHT,icon_{index}}},\n')
        file.write('};\n\n')
        file.write('const struct aero_icon *aero_icon_get(enum aero_icon_id id)\n{\n')
        file.write('    return (unsigned int)id<AERO_ICON_COUNT ? &icons[(unsigned int)id] : (const struct aero_icon *)0;\n}\n')
        file.write('\n')
        file.write('static int32_t floor_256(int32_t value)\n{\n')
        file.write('    return value>=0 ? value/256 : -((-value+255)/256);\n}\n\n')
        file.write('static uint32_t sample(const struct aero_icon *icon,int32_t fx,int32_t fy)\n{\n')
        file.write('    int32_t x0=floor_256(fx),y0=floor_256(fy);\n')
        file.write('    uint32_t wx=(uint32_t)(fx-x0*256),wy=(uint32_t)(fy-y0*256);\n')
        file.write('    uint32_t channels[4]={0,0,0,0};\n')
        file.write('    for(unsigned int corner=0;corner<4;++corner) {\n')
        file.write('        int32_t sx=x0+(corner&1u),sy=y0+(corner>>1);\n')
        file.write('        if(sx<0 || sy<0 || sx>=icon->width || sy>=icon->height) { continue; }\n')
        file.write('        uint32_t pixel=icon->argb[(uint64_t)(uint32_t)sy*icon->width+(uint32_t)sx];\n')
        file.write('        uint32_t weight=(corner&1u ? wx : 256u-wx)*(corner&2u ? wy : 256u-wy);\n')
        file.write('        uint32_t alpha=pixel>>24;\n')
        file.write('        channels[0]+=alpha*weight;\n')
        file.write('        channels[1]+=((pixel>>16)&255u)*alpha*weight/255u;\n')
        file.write('        channels[2]+=((pixel>>8)&255u)*alpha*weight/255u;\n')
        file.write('        channels[3]+=(pixel&255u)*alpha*weight/255u;\n')
        file.write('    }\n')
        file.write('    uint32_t alpha=(channels[0]+32768u)/65536u;\n')
        file.write('    if(!alpha) { return 0; }\n')
        file.write('    uint32_t red=channels[1]/(256u*alpha),green=channels[2]/(256u*alpha),blue=channels[3]/(256u*alpha);\n')
        file.write('    return (alpha<<24)|(red<<16)|(green<<8)|blue;\n}\n\n')
        file.write('void aero_draw_icon(struct aero_canvas *canvas,const struct aero_icon *icon,int32_t x,int32_t y,\n')
        file.write('                    uint32_t width,uint32_t height)\n{\n')
        file.write('    if(!canvas || !icon || !icon->argb || !icon->width || !icon->height ||\n')
        file.write('       icon->width>64u || icon->height>64u || !width || !height || width>128u || height>128u) { return; }\n')
        file.write('    int64_t clip_left=canvas->origin_x,clip_top=canvas->origin_y;\n')
        file.write('    int64_t clip_right=clip_left+canvas->width,clip_bottom=clip_top+canvas->height;\n')
        file.write('    for(unsigned int depth=0;depth<canvas->clip_depth;++depth) {\n')
        file.write('        const struct aero_render_clip *clip=&canvas->clips[depth];\n')
        file.write('        if(clip_left<clip->x) { clip_left=clip->x; } if(clip_top<clip->y) { clip_top=clip->y; }\n')
        file.write('        if(clip_right>(int64_t)clip->x+clip->width) { clip_right=(int64_t)clip->x+clip->width; }\n')
        file.write('        if(clip_bottom>(int64_t)clip->y+clip->height) { clip_bottom=(int64_t)clip->y+clip->height; }\n')
        file.write('    }\n')
        file.write('    int64_t first_x=x>clip_left ? x : clip_left,first_y=y>clip_top ? y : clip_top;\n')
        file.write('    int64_t last_x=(int64_t)x+width<clip_right ? (int64_t)x+width : clip_right;\n')
        file.write('    int64_t last_y=(int64_t)y+height<clip_bottom ? (int64_t)y+height : clip_bottom;\n')
        file.write('    for(int64_t py=first_y;py<last_y;++py) {\n')
        file.write('        uint32_t row=(uint32_t)(py-y);\n')
        file.write('        if(py<INT32_MIN || py>INT32_MAX) { continue; }\n')
        file.write('        int32_t fy=(int32_t)(((uint64_t)(2u*row+1u)*icon->height*128u)/height)-128;\n')
        file.write('        for(int64_t px=first_x;px<last_x;++px) {\n')
        file.write('            uint32_t column=(uint32_t)(px-x);\n')
        file.write('            if(px<INT32_MIN || px>INT32_MAX) { continue; }\n')
        file.write('            int32_t fx=(int32_t)(((uint64_t)(2u*column+1u)*icon->width*128u)/width)-128;\n')
        file.write('            uint32_t pixel=sample(icon,fx,fy); if(pixel>>24) { aero_put_pixel(canvas,(int32_t)px,(int32_t)py,pixel); }\n')
        file.write('        }\n    }\n}\n')


if __name__ == '__main__':
    main()
