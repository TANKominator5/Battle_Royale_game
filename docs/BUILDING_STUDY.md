# Building study (reference models, inspiration only)

The user supplied 11 building models (glTF) as references for the hand-made map's landmarks
(milestone 2). They come from another game, so **none of these files, meshes or textures is
shipped or copied**. This study only records proportions and style, so that our own buildings,
which the PC map tool generates from data in `tools/baker/buildings.c`, read as solid and
believable.

Models are referred to by the hash in their file name. They were measured with a small
glTF reader and rendered (front, side, top, two isometric views) on the PC. The renders stay
outside the repository.

## Units

| Model | Raw size (units) | Scale | Real size check |
|---|---|---|---|
| 102ef1a5 (factory), 6ec76242, bb981612, 836c439f, 28cfc1b1, 97b2e95b, 4fa27bcc | 1,900-12,700 | **cm** (÷100) | storey lines every 3.3-5.5 m, doors ~2.1 m |
| 4371cf01, 946480b6 (two-storey houses) | 23-32 | **m** | storeys ~3.5 m |
| 50df7747 (hut) | 4.3 | **m** | door 2.0 m |
| 2161c566 (three-storey house) | 41,800 | **mm** (÷1000) | storeys ~3.6 m; the bounding box (41.8 x 39.6 x 25.7 m) is inflated by loose parts |

Almost every model sits on a **concrete plinth 3-9 m deep below its floor** (it is meant to be sunk
into uneven ground) and has an external stair or ramp down to the street.

## The models

### 102ef1a5: the factory (basis for our Military Base command centre)
| | |
|---|---|
| Size | 113.9 x 74.8 m above the plinth (main hall 94 x 42 m); top of chimneys 45.1 m; plinth 8.8 m deep |
| Floors | end block with 4-5 levels (slabs at 3.3, 8.9, 14.4, 19.8, 24.8 m, ~5.5 m storeys); tall single-volume hall |
| Roof | long **sawtooth roof** in alternating red, blue and grey bays; flat roof on the end block with a **round helipad** |
| Facade | grey concrete panels (#909090, #505050), small blue-grey windows in bands |
| Windows | ~1.5 x 1.2 m, about every 4 m, in horizontal bands per level |
| Features | raised platform with **two wide stair flights**; **six tall chimneys** in a row along the front; three machinery bays (blue tanks on pads); pipe gantry; railing on the roof edge |
| Textures | one atlas (`Replace_D`), no normal map; 13,787 triangles |

### 6ec76242: apartment block
| | |
|---|---|
| Size | 36.7 x 24.7 m, 15.5 m high, plinth 4.4 m |
| Floors | 4 (ground storey taller; slabs at ~3.3/4.3, 7.1/8.1, 10.9/11.9 m) |
| Roof | flat, railing round the edge, **stair penthouse** for roof access |
| Facade | grey ground storey, dark brown upper storeys; trim band at every slab |
| Windows | ~1.2 x 1.4 m, ~2.8 m apart, stacked in columns |
| Features | external ramp stair to a first-floor landing; L-shaped plan with courtyard notch |
| Textures | `building_01` diffuse + normal; 10,853 triangles |

### bb981612: two concrete blocks joined by a walkway
| | |
|---|---|
| Size | 28.4 x 30.9 m, 8.1 m high |
| Floors | 1 tall storey each (~6.5 m) |
| Roof | flat, crates on top |
| Facade | beige-grey raw concrete (#909070, #707050) |
| Features | open colonnade walkway between the blocks; ramp; reads as unfinished or semi-ruined (useful for Hillcrest Ruins) |
| Textures | `building_08`; 2,840 triangles |

### 836c439f: stepped two-storey house
| | |
|---|---|
| Size | 19.3 x 18.0 m, 11.3 m |
| Floors | 2 + roof penthouse |
| Roof | flat, stepped, railings |
| Facade | grey concrete ground floor, blue-grey upper band |
| Features | open veranda, external ramp stair, L-plan |
| Textures | `building_03`; 5,547 triangles |

### 4371cf01 and 946480b6: two-storey houses
| | 4371cf01 | 946480b6 |
|---|---|---|
| Size | 20.2 x 20.1 m (incl. stair), 10.6 m | 22.8 x 20.9 m, 9.6 m |
| Floors | 2 (~3.5 m) | 2 |
| Roof | hipped brown roof, deep overhang | flat with parapet |
| Facade | brown brick lower storey, grey plaster upper | grey plaster over brown brick |
| Windows | tall narrow windows with bars, ~2.5 m apart | recessed central balcony |
| Features | side external stair | front ramp stair |
| Triangles | 2,867 | 2,736 |

### 50df7747: hut
| | |
|---|---|
| Size | 4.3 x 2.8 m, 3.7 m |
| Floors | 1 |
| Roof | red gable |
| Facade | white panels, grey concrete base; large window openings |
| Features | panelled door, three-step concrete stoop |
| Textures | four photo textures; 2,987 triangles |

### 28cfc1b1, 97b2e95b, 4fa27bcc: small concrete houses
| | 28cfc1b1 | 97b2e95b | 4fa27bcc |
|---|---|---|---|
| Size | 14.9 x 13.2 m, 11.3 m | 15.4 x 15.3 m, 11.1 m | 25.8 x 15.7 m, 7.6 m |
| Floors | 2 + penthouse | 2 + open frame | 2 |
| Roof | flat, mono-pitch penthouse | unfinished top, columns | flat, railing, stair hut |
| Facade | dark green plaster, grey trim bands | brick ground floor, grey concrete above | dark brown |
| Features | ramp stair | chimney stack, awnings, two ramps | entrance canopy |
| Triangles | 3,731 | 6,471 | 6,326 |

### 2161c566: three-storey house
| | |
|---|---|
| Size | about 17 x 16 m, ~11 m (storeys ~3.6 m) |
| Floors | 3 |
| Roof | roof terrace with railing and stair hut |
| Facade | brick lower storey, green upper band |
| Features | garage openings; full interior (tile, carpet, wood veneer) |
| Textures | 20 materials; 12,777 triangles |

## What we take from them

1. **Storey height 3.3-3.6 m** for houses; 4-5.5 m for industrial and military buildings.
2. **Two-tone facades**: a darker base storey (brick, concrete) under lighter upper storeys.
3. **Trim bands** at every slab line, and parapets or railings on flat roofs.
4. **Roof access** through a stair penthouse; flat roofs are play spaces.
5. **Window rhythm**: ~1.2-1.5 m windows every 2.5-4 m, stacked in columns or bands.
6. **Industrial vocabulary** (from 102ef1a5): sawtooth roof bays, chimney rows, rooftop helipad,
   machinery bays, raised platform with broad stairs.
7. **Budget**: the references cost 2,700-13,800 triangles each. Our buildings must cost
   ~300-1,500 near (the hand-made map's per-area cap is 3,600 near / 700 far, including terrain
   and trees), so the look comes from massing, colour and a few big features, not detail.
