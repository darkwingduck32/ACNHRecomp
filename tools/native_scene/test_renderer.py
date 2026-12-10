"""Run a local native renderer smoke test without a reference game process."""
from dataclasses import replace
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from snapshot import (FoliageTextures, GrassEdgeParameters, GrassParameters, GrassTextures,
                      Instance, Mesh, Scene, SkinInfluence, Sprite, Texture, write_snapshot)


def transform(x, depth):
    return (1, 0, 0, x, 0, 1, 0, 0, 0, 0, 1, depth)

def check_alpha_blend(executable, local):
    points = ((-.27, -.6, 0), (.27, -.6, 0), (0, .6, 0))
    solid = Mesh(points, (0, 1, 2))
    glass = replace(solid, texcoords=((0, 0),) * 3, texture=0, alpha_blend=True)
    skin = replace(glass, skin=(SkinInfluence((0, 0, 0, 0), (255, 0, 0, 0)),) * 3, joint_count=1)
    back_face = replace(glass, indices=(0, 2, 1))
    white, red, blue, yellow = (1, 1, 1, 1), (1, 0, 0, 1), (0, 0, 1, 1), (1, 1, 0, 1)
    scene = Scene(96, 32, (1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1),
                  (solid, glass, skin, back_face), (
                      Instance(2, red, transform(-.65, .7), palette_offset=0),
                      Instance(1, blue, transform(-.65, .5)),
                      Instance(0, white, transform(-.65, .8)),
                      Instance(1, red, transform(0, .7)),
                      Instance(0, yellow, transform(0, .1)),
                      Instance(3, red, transform(.65, .1)),
                      Instance(0, yellow, transform(.65, .8)),
                  ), (Texture(1, 1, bytes((255, 255, 255, 128))),), bone_palette=(transform(0, -.3),))
    fixture, output, reordered = (local / name for name in ('glass.nxs', 'glass.ppm', 'glass-reordered.ppm'))
    write_snapshot(fixture, scene)
    arguments = [str(executable), '--frustum-cull', str(fixture)]
    subprocess.run([*arguments, str(output)], cwd=local, capture_output=True, check=True)
    write_snapshot(fixture, replace(scene, instances=scene.instances[::-1]))
    subprocess.run([*arguments, str(reordered)], cwd=local, capture_output=True, check=True)
    pixels = output.read_bytes()
    assert pixels == reordered.read_bytes(), 'transparent overlay order must follow posed depth'
    for x, expected in ((17, (191, 63, 127)), (48, (255, 255, 0)), (79, (255, 255, 0))):
        at = len(b'P6\n96 32\n255\n') + (16 * 96 + x) * 3
        assert all(abs(a - b) <= 1 for a, b in zip(pixels[at:at + 3], expected, strict=True)), pixels[at:at + 3]
    fixture.write_bytes(fixture.read_bytes()[:-1])
    rejected = local / 'glass-rejected.ppm'
    invalid = subprocess.run([*arguments, str(rejected)], cwd=local, capture_output=True)
    assert invalid.returncode and not rejected.exists(), 'truncated transparent material table must fail'


def check_grass_edge(executable):
    mesh = Mesh(((-1, -1, .5), (1, -1, .5), (-1, 1, .5), (1, 1, .5)), (0, 1, 2, 1, 3, 2),
                grass=GrassTextures(0, 1, 2))
    model = transform(0, 0)
    zero = (0, 0, 0, 0)
    grass = GrassParameters(zero, zero, zero, zero, 0)
    mix = Texture(1, 1, bytes((255, 255, 0, 255)))
    base = Texture(1, 1, bytes((0, 0, 0, 255)), srgb=True, clamp=True)
    normal = Texture(4, 4, bytes(16), bc5_signed=True)
    red = Texture(1, 1, bytes((255, 0, 0, 255)), srgb=True, clamp=True)
    green = Texture(1, 1, bytes((0, 255, 0, 255)), srgb=True, clamp=True)
    scene = Scene(32, 32, (*model, 0, 0, 0, 1), (mesh,), (Instance(0, (1, 1, 1, 1), model),),
                  (mix, base, normal, red, green), grass=grass)
    eye = (2, 1 / 32, .5)
    red_edge = replace(scene, grass_edge=GrassEdgeParameters(3, eye, 0))
    green_edge = replace(scene, grass_edge=GrassEdgeParameters(4, eye, 1))
    frames = (scene, red_edge, green_edge, scene, red_edge, red_edge)
    expected = ((0, 0, 0), (255, 0, 0), (0, 255, 0), (0, 0, 0), (255, 0, 0), (255, 0, 0))
    with TemporaryDirectory() as directory:
        local = Path(directory)
        arguments = [str(executable)]
        outputs = []
        for index, frame in enumerate(frames):
            fixture, output = local / f'{index}.nxs', local / f'{index}.ppm'
            write_snapshot(fixture, frame)
            arguments.extend((str(fixture), str(output)))
            outputs.append(output)
        result = subprocess.run(arguments, cwd=local, check=True, capture_output=True, text=True)
        assert 'Validation Error' not in result.stderr and 'SYNC-HAZARD' not in result.stderr, result.stderr
        center = len(b'P6\n32 32\n255\n') + (16 * 32 + 16) * 3
        for output, pixel in zip(outputs, expected, strict=True):
            assert output.read_bytes()[center:center + 3] == bytes(pixel), f'incorrect grass atlas in {output.name}'
    print('Signed-BC5 grass edge smoke passed with alternating atlas bindings')


def main(executable):
    width, height = 128, 96
    mesh = Mesh(((-0.35, -0.45, 0), (0.35, -0.45, 0), (0, 0.45, 0)), (0, 1, 2))
    overlapping_mesh = Mesh(mesh.positions, (1, 2, 0))
    scene = Scene(width, height, (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1), (mesh, overlapping_mesh), (
        Instance(0, (1, 0, 0, 1), transform(-0.5, 0.2)),
        Instance(0, (0, 1, 0, 1), transform(-0.5, 0.8)),
        Instance(1, (0, 0, 1, 1), transform(0.5, 0.4)),
        Instance(0, (1, 1, 0, 1), transform(0.5, 0.4)),
    ))
    with TemporaryDirectory() as directory:
        local = Path(directory)
        fixture = local / 'triangles.nxs'
        write_snapshot(fixture, scene)
        first, second = local / 'first.ppm', local / 'second.ppm'
        result = subprocess.run([str(executable), str(fixture), str(first), str(fixture), str(second)],
                                cwd=local, check=True, capture_output=True, text=True)
        assert result.stdout.count('instances=4 draws=3') == 2, 'adjacent instances share one indexed draw'

        image = first.read_bytes()
        assert image == second.read_bytes(), 'identical snapshot produced different images'
        header = f'P6\n{width} {height}\n255\n'.encode('ascii')
        assert image.startswith(header) and len(image) == len(header) + width * height * 3, 'PPM layout'

        def pixel(x, y):
            start = len(header) + (y * width + x) * 3
            return image[start:start + 3]

        assert pixel(width // 4, height // 2) == bytes((255, 0, 0)), 'near instance occludes far instance'
        assert pixel(width * 3 // 4, height // 2) == bytes((0, 0, 255)), 'first mesh wins an equal-depth overlap'
        assert pixel(width // 2, height - 2) not in (bytes((255, 0, 0)), bytes((0, 0, 255))), 'background'
        assert pixel(width // 4 - 12, height // 3) == bytes((255, 0, 0)), 'positive viewport places triangle base above center'

        grade = Texture(1, 2, bytes((255, 0, 0, 255, 0, 255, 0, 255)), srgb=True, clamp=True, repeat_v=True)
        gray = Texture(1, 1, bytes((128, 128, 128, 255)))
        opacity = Texture(1, 1, bytes((64, 64, 64, 255)))
        trunk = replace(mesh, texcoords=((0, 0), (1, 0), (0, 1)), foliage=FoliageTextures(0, 1))
        leaf = replace(trunk, foliage=FoliageTextures(0, 1, 2), alpha_cutoff=.5)
        forest = replace(scene, meshes=(trunk, leaf), textures=(gray, grade, opacity), instances=(
            Instance(0, (1, 1, 1, 1), transform(-.5, .3), foliage_v=-.25),
            Instance(0, (1, 1, 1, 1), transform(.5, .3), foliage_v=.25),
            Instance(1, (1, 1, 1, 1), transform(-.5, .2), foliage_v=.25),
        ))
        forest_input = local / 'forest.nxs'
        write_snapshot(forest_input, forest)
        subprocess.run([str(executable), str(forest_input), str(first)], cwd=local, check=True, capture_output=True)
        forest_bytes = first.read_bytes()
        for x, color in ((width // 4, (0, 255, 0)), (width * 3 // 4, (255, 0, 0))):
            at = len(header) + (height // 2 * width + x) * 3
            assert forest_bytes[at:at + 3] == bytes(color), 'per-instance grade repeats V and preserves independent leaf alpha'

        atlases = (Texture(1, 1, bytes((255, 255, 255, 255)), clamp=True),)
        uv = (0, 0, 1, 1)
        layers = (Sprite(0, (.125, .25, .375, .75), uv, (0, 0, 1, .5)),
                  Sprite(0, (.125, .375, .375, .625), uv, (0, 1, 0, .5)))
        composite, plain = local / 'composite.nxs', local / 'plain.nxs'
        write_snapshot(composite, replace(scene, textures=atlases, sprites=layers))
        write_snapshot(plain, replace(scene, textures=atlases))
        result = subprocess.run([str(executable), str(composite), str(first), str(plain), str(second)],
                                cwd=local, check=True, capture_output=True, text=True)
        assert result.stdout.count('sprite_draws=1') == 1, 'one ordered atlas batch, no stale sprites on the next frame'
        composite_bytes = first.read_bytes()
        assert second.read_bytes() == image, 'a following plain scene retains no HUD operations'
        start = len(header) + (height // 2 * width + width // 4) * 3
        assert all(abs(channel - expected) <= 1 for channel, expected in
                   zip(composite_bytes[start:start + 3], (64, 128, 64))), 'ordered UI blends over opaque geometry'
        composite.write_bytes(composite.read_bytes()[:-1])
        rejected = local / 'rejected.ppm'
        invalid = subprocess.run([str(executable), str(composite), str(rejected)], cwd=local, capture_output=True)
        assert invalid.returncode and not rejected.exists(), 'truncated UI input must fail with no readback'

        fixture.write_bytes(fixture.read_bytes()[:-1])
        invalid = subprocess.run([str(executable), str(fixture), str(rejected)], cwd=local, capture_output=True)
        assert invalid.returncode and not rejected.exists(), 'truncated input must fail with no readback'
        check_alpha_blend(executable, local)
    print('Native Vulkan smoke passed: projection, instances, occlusion, readback, malformed input')


if __name__ == '__main__':
    if len(sys.argv) not in (2, 3) or (len(sys.argv) == 3 and sys.argv[2] != '--grass-edge'):
        raise SystemExit('usage: test_renderer.py <native_scene_renderer executable> [--grass-edge]')
    executable = Path(sys.argv[1]).resolve(strict=True)
    main(executable)
    if len(sys.argv) == 3:
        check_grass_edge(executable)
