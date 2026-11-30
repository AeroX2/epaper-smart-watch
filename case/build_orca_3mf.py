"""Package the case (body with outer fuzzy skin, lid, compact USB flap, and 3-color face-down
chapter ring) into a ready-to-slice OrcaSlicer 3MF, case.3mf, from the STEP files exported from
case.FCStd (case.step, case-lid.step, case-usb-flap.step, case-chapter-*.step). The Snapmaker U1
printer and filament settings are carried over from the existing case.3mf.

Run from the repository root with FreeCAD's Python:
    freecadcmd -c "import runpy; runpy.run_path('case/build_orca_3mf.py')"
"""

import os
import tempfile
import uuid
import zipfile

import FreeCAD as App
import MeshPart
import Part

HERE = os.path.dirname(os.path.abspath(__file__))
TEMPLATE = os.path.join(HERE, "case.3mf")  # also the output: read first
NAME = "case"
OUT_3MF = os.path.join(HERE, NAME + ".3mf")


def load_step_mesh(filename, flip_x180=False, deflection=0.015):
    shape = Part.Shape()
    shape.read(os.path.join(HERE, filename))
    if flip_x180:
        shape.rotate(App.Vector(0, 0, 0), App.Vector(1, 0, 0), 180)
    mesh = MeshPart.meshFromShape(
        Shape=shape, LinearDeflection=deflection, AngularDeflection=0.2, Relative=False
    )
    return mesh


def write_object_model(obj_id, mesh, offset=(0.0, 0.0, 0.0)):
    ox, oy, oz = offset
    verts = []
    for p in mesh.Points:
        verts.append(f'     <vertex x="{p.x + ox:.5f}" y="{p.y + oy:.5f}" z="{p.z + oz:.5f}"/>')
    tris = []
    for f in mesh.Facets:
        i0, i1, i2 = f.PointIndices
        tris.append(f'     <triangle v1="{i0}" v2="{i1}" v3="{i2}"/>')
    return (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<model unit="millimeter" xml:lang="en-US"'
        ' xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02"'
        ' xmlns:BambuStudio="http://schemas.bambulab.com/package/2021"'
        ' xmlns:p="http://schemas.microsoft.com/3dmanufacturing/production/2015/06"'
        ' requiredextensions="p">\n'
        ' <metadata name="BambuStudio:3mfVersion">1</metadata>\n'
        ' <resources>\n'
        f'  <object id="{obj_id}" p:UUID="{uuid.uuid4()}" type="model">\n'
        '   <mesh>\n'
        '    <vertices>\n'
        + "\n".join(verts) + "\n"
        '    </vertices>\n'
        '    <triangles>\n'
        + "\n".join(tris) + "\n"
        '    </triangles>\n'
        '   </mesh>\n'
        '  </object>\n'
        ' </resources>\n'
        '</model>\n'
    ).encode("utf-8")


# 1. Load and orient all v32 parts cleanly for printing (Z >= 0, centered around origin)
case_mesh = load_step_mesh(NAME + ".step", flip_x180=False, deflection=0.02)
lid_mesh = load_step_mesh(NAME + "-lid.step", flip_x180=True, deflection=0.02)  # inside rim flat on bed, vents up
flap_mesh = load_step_mesh(NAME + "-usb-flap.step", flip_x180=False, deflection=0.015)

# Chapter ring parts are already exported face-down at Z=0..0.40 in exact alignment!
ch_ring_mesh = load_step_mesh(NAME + "-chapter-ring.step", flip_x180=False, deflection=0.01)
ch_ticks_mesh = load_step_mesh(NAME + "-chapter-ticks.step", flip_x180=False, deflection=0.01)
ch_pip_mesh = load_step_mesh(NAME + "-chapter-pip12.step", flip_x180=False, deflection=0.01)


def center_xy_z0(mesh):
    bb = mesh.BoundBox
    cx = (bb.XMin + bb.XMax) / 2.0
    cy = (bb.YMin + bb.YMax) / 2.0
    return (-cx, -cy, -bb.ZMin), (bb.XLength, bb.YLength, bb.ZLength)


case_off, case_sz = center_xy_z0(case_mesh)
lid_off, lid_sz = center_xy_z0(lid_mesh)
flap_off, flap_sz = center_xy_z0(flap_mesh)

# Shared offset for all 3 chapter-ring parts so they stay 100% locked in alignment!
ch_bb = ch_ring_mesh.BoundBox
ch_off = (-(ch_bb.XMin + ch_bb.XMax) / 2.0, -(ch_bb.YMin + ch_bb.YMax) / 2.0, -ch_bb.ZMin)
ch_sz = (ch_bb.XLength, ch_bb.YLength, ch_bb.ZLength)

# Build individual /3D/Objects/*.model files
# Object IDs in 3dmodel.model:
#   Case assembly:    wrapper id=10, part id=1  (case_v32.model)
#   Lid assembly:     wrapper id=20, part id=2  (lid_v32.model)
#   Flap assembly:    wrapper id=30, part id=3  (flap_v32.model)
#   Chapter assembly: wrapper id=40, parts id=4 (ring), 5 (ticks), 6 (pip12)
object_files = {
    "3D/Objects/case_v32.model": write_object_model(1, case_mesh, case_off),
    "3D/Objects/lid_v32.model": write_object_model(2, lid_mesh, lid_off),
    "3D/Objects/flap_v32.model": write_object_model(3, flap_mesh, flap_off),
    "3D/Objects/chapter_ring_v32.model": write_object_model(4, ch_ring_mesh, ch_off),
    "3D/Objects/chapter_ticks_v32.model": write_object_model(5, ch_ticks_mesh, ch_off),
    "3D/Objects/chapter_pip12_v32.model": write_object_model(6, ch_pip_mesh, ch_off),
}

# Plate positions (Snapmaker U1 bed center ~135, 135)
POS_CASE = (102.0, 135.0)
POS_LID = (168.0, 135.0)
POS_FLAP = (135.0, 92.0)
POS_CHAPTER = (135.0, 182.0)

# Note: In Orca/Bambu 3MF, object meshes sit at Z=0..H and build item transform translates them to (X, Y, 0).
model_3d = f'''<?xml version="1.0" encoding="UTF-8"?>
<model unit="millimeter" xml:lang="en-US" xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02" xmlns:BambuStudio="http://schemas.bambulab.com/package/2021" xmlns:p="http://schemas.microsoft.com/3dmanufacturing/production/2015/06" requiredextensions="p">
 <metadata name="Application">BambuStudio-02.08.01.55</metadata>
 <metadata name="OrcaSlicer">2.5.0</metadata>
 <metadata name="BambuStudio:3mfVersion">1</metadata>
 <metadata name="Title">Watch Case v32 (34mm + 22mm Open Lugs + Multicolor Chapter Ring)</metadata>
 <resources>
  <object id="10" p:UUID="{uuid.uuid4()}" type="model">
   <components>
    <component p:path="/3D/Objects/case_v32.model" objectid="1" p:UUID="{uuid.uuid4()}" transform="1 0 0 0 1 0 0 0 1 0 0 0"/>
   </components>
  </object>
  <object id="20" p:UUID="{uuid.uuid4()}" type="model">
   <components>
    <component p:path="/3D/Objects/lid_v32.model" objectid="2" p:UUID="{uuid.uuid4()}" transform="1 0 0 0 1 0 0 0 1 0 0 0"/>
   </components>
  </object>
  <object id="30" p:UUID="{uuid.uuid4()}" type="model">
   <components>
    <component p:path="/3D/Objects/flap_v32.model" objectid="3" p:UUID="{uuid.uuid4()}" transform="1 0 0 0 1 0 0 0 1 0 0 0"/>
   </components>
  </object>
  <object id="40" p:UUID="{uuid.uuid4()}" type="model">
   <components>
    <component p:path="/3D/Objects/chapter_ring_v32.model" objectid="4" p:UUID="{uuid.uuid4()}" transform="1 0 0 0 1 0 0 0 1 0 0 0"/>
    <component p:path="/3D/Objects/chapter_ticks_v32.model" objectid="5" p:UUID="{uuid.uuid4()}" transform="1 0 0 0 1 0 0 0 1 0 0 0"/>
    <component p:path="/3D/Objects/chapter_pip12_v32.model" objectid="6" p:UUID="{uuid.uuid4()}" transform="1 0 0 0 1 0 0 0 1 0 0 0"/>
   </components>
  </object>
 </resources>
 <build p:UUID="{uuid.uuid4()}">
  <item objectid="10" p:UUID="{uuid.uuid4()}" transform="1 0 0 0 1 0 0 0 1 {POS_CASE[0]:.3f} {POS_CASE[1]:.3f} 0" printable="1"/>
  <item objectid="20" p:UUID="{uuid.uuid4()}" transform="1 0 0 0 1 0 0 0 1 {POS_LID[0]:.3f} {POS_LID[1]:.3f} 0" printable="1"/>
  <item objectid="30" p:UUID="{uuid.uuid4()}" transform="1 0 0 0 1 0 0 0 1 {POS_FLAP[0]:.3f} {POS_FLAP[1]:.3f} 0" printable="1"/>
  <item objectid="40" p:UUID="{uuid.uuid4()}" transform="1 0 0 0 1 0 0 0 1 {POS_CHAPTER[0]:.3f} {POS_CHAPTER[1]:.3f} 0" printable="1"/>
 </build>
</model>
'''.encode("utf-8")

model_settings = f'''<?xml version="1.0" encoding="UTF-8"?>
<config>
  <object id="10" auto_drop="1">
    <metadata key="name" value="Watch Case v32 (Fuzzy Outer)"/>
    <metadata key="extruder" value="2"/>
    <metadata key="fuzzy_skin" value="contour"/>
    <metadata key="fuzzy_skin_thickness" value="0.08"/>
    <metadata key="fuzzy_skin_point_distance" value="0.2"/>
    <part id="1" subtype="normal_part">
      <metadata key="name" value="case"/>
      <metadata key="matrix" value="1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1"/>
      <metadata key="source_file" value="case.step"/>
      <metadata key="source_object_id" value="0"/>
      <metadata key="source_volume_id" value="0"/>
    </part>
  </object>
  <object id="20" auto_drop="1">
    <metadata key="name" value="Lid v32"/>
    <metadata key="extruder" value="2"/>
    <metadata key="enable_support" value="0"/>
    <part id="2" subtype="normal_part">
      <metadata key="name" value="case-lid"/>
      <metadata key="matrix" value="1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1"/>
      <metadata key="source_file" value="case-lid.step"/>
      <metadata key="source_object_id" value="0"/>
      <metadata key="source_volume_id" value="0"/>
    </part>
  </object>
  <object id="30" auto_drop="1">
    <metadata key="name" value="USB Flap v32"/>
    <metadata key="extruder" value="2"/>
    <metadata key="enable_support" value="0"/>
    <part id="3" subtype="normal_part">
      <metadata key="name" value="case-usb-flap"/>
      <metadata key="matrix" value="1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1"/>
      <metadata key="source_file" value="case-usb-flap.step"/>
      <metadata key="source_object_id" value="0"/>
      <metadata key="source_volume_id" value="0"/>
    </part>
  </object>
  <object id="40" auto_drop="1">
    <metadata key="name" value="Chapter Ring Multicolor v32 (Face-Down)"/>
    <metadata key="extruder" value="2"/>
    <metadata key="enable_support" value="0"/>
    <part id="4" subtype="normal_part">
      <metadata key="name" value="Chapter Ring (Black)"/>
      <metadata key="extruder" value="2"/>
      <metadata key="matrix" value="1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1"/>
      <metadata key="source_file" value="case-chapter-ring.step"/>
      <metadata key="source_object_id" value="0"/>
      <metadata key="source_volume_id" value="0"/>
    </part>
    <part id="5" subtype="normal_part">
      <metadata key="name" value="Chapter Ticks (Grey/White)"/>
      <metadata key="extruder" value="3"/>
      <metadata key="matrix" value="1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1"/>
      <metadata key="source_file" value="case-chapter-ticks.step"/>
      <metadata key="source_object_id" value="0"/>
      <metadata key="source_volume_id" value="0"/>
    </part>
    <part id="6" subtype="normal_part">
      <metadata key="name" value="Chapter 12h Pip (Accent)"/>
      <metadata key="extruder" value="4"/>
      <metadata key="matrix" value="1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1"/>
      <metadata key="source_file" value="case-chapter-pip12.step"/>
      <metadata key="source_object_id" value="0"/>
      <metadata key="source_volume_id" value="0"/>
    </part>
  </object>
  <plate>
    <metadata key="plater_id" value="1"/>
    <metadata key="plater_name" value="Watch v32"/>
    <metadata key="locked" value="false"/>
    <metadata key="filament_map_mode" value="Auto For Flush"/>
    <metadata key="filament_maps" value="1 2 3 4"/>
    <metadata key="filament_volume_maps" value="0 0 0 0"/>
    <model_instance>
      <metadata key="object_id" value="10"/>
      <metadata key="instance_id" value="0"/>
      <metadata key="identify_id" value="1001"/>
    </model_instance>
    <model_instance>
      <metadata key="object_id" value="20"/>
      <metadata key="instance_id" value="0"/>
      <metadata key="identify_id" value="1002"/>
    </model_instance>
    <model_instance>
      <metadata key="object_id" value="30"/>
      <metadata key="instance_id" value="0"/>
      <metadata key="identify_id" value="1003"/>
    </model_instance>
    <model_instance>
      <metadata key="object_id" value="40"/>
      <metadata key="instance_id" value="0"/>
      <metadata key="identify_id" value="1004"/>
    </model_instance>
  </plate>
  <assemble>
   <assemble_item object_id="10" instance_id="0" transform="1 0 0 0 1 0 0 0 1 {POS_CASE[0]:.3f} {POS_CASE[1]:.3f} 0" offset="0 0 0" />
   <assemble_item object_id="20" instance_id="0" transform="1 0 0 0 1 0 0 0 1 {POS_LID[0]:.3f} {POS_LID[1]:.3f} 0" offset="0 0 0" />
   <assemble_item object_id="30" instance_id="0" transform="1 0 0 0 1 0 0 0 1 {POS_FLAP[0]:.3f} {POS_FLAP[1]:.3f} 0" offset="0 0 0" />
   <assemble_item object_id="40" instance_id="0" transform="1 0 0 0 1 0 0 0 1 {POS_CHAPTER[0]:.3f} {POS_CHAPTER[1]:.3f} 0" offset="0 0 0" />
  </assemble>
</config>
'''.encode("utf-8")

rels_3d = '''<?xml version="1.0" encoding="UTF-8"?>
<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
 <Relationship Target="/3D/Objects/case_v32.model" Id="rel-1" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/>
 <Relationship Target="/3D/Objects/lid_v32.model" Id="rel-2" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/>
 <Relationship Target="/3D/Objects/flap_v32.model" Id="rel-3" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/>
 <Relationship Target="/3D/Objects/chapter_ring_v32.model" Id="rel-4" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/>
 <Relationship Target="/3D/Objects/chapter_ticks_v32.model" Id="rel-5" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/>
 <Relationship Target="/3D/Objects/chapter_pip12_v32.model" Id="rel-6" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/>
</Relationships>
'''.encode("utf-8")

# Copy Snapmaker U1 project settings, content types, and root rels from the template
keep_from_template = {
    "[Content_Types].xml",
    "_rels/.rels",
    "Metadata/project_settings.config",
    "Metadata/filament_sequence.json",
}

with zipfile.ZipFile(TEMPLATE, "r") as ztpl:
    template_files = {name: ztpl.read(name) for name in ztpl.namelist() if name in keep_from_template}

tmp_fd, tmp_3mf = tempfile.mkstemp(prefix=".case-", suffix=".3mf.tmp", dir=HERE)
os.close(tmp_fd)
try:
    with zipfile.ZipFile(tmp_3mf, "w", zipfile.ZIP_DEFLATED) as zout:
        for name, data in template_files.items():
            zout.writestr(name, data)
        zout.writestr("3D/3dmodel.model", model_3d)
        zout.writestr("3D/_rels/3dmodel.model.rels", rels_3d)
        zout.writestr("Metadata/model_settings.config", model_settings)
        for path, data in object_files.items():
            zout.writestr(path, data)
    os.replace(tmp_3mf, OUT_3MF)
except BaseException:
    if os.path.exists(tmp_3mf):
        os.unlink(tmp_3mf)
    raise

print("Wrote", OUT_3MF)
print(f"  Case:    {case_sz[0]:.1f} x {case_sz[1]:.1f} x {case_sz[2]:.1f} mm  (extruder 2, fuzzy_skin=contour 0.08/0.2)")
print(f"  Lid:     {lid_sz[0]:.1f} x {lid_sz[1]:.1f} x {lid_sz[2]:.1f} mm  (extruder 2, flipped flat)")
print(f"  Flap:    {flap_sz[0]:.1f} x {flap_sz[1]:.1f} x {flap_sz[2]:.1f} mm  (extruder 2)")
print(f"  Chapter: {ch_sz[0]:.1f} x {ch_sz[1]:.1f} x {ch_sz[2]:.1f} mm  (3 locked parts: ring=ext2, ticks=ext3, pip12=ext4)")
