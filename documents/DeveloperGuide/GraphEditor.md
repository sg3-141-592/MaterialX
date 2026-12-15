# MaterialX Graph Editor

The MaterialX Graph Editor is an example application for visualizing, creating, and editing MaterialX graphs.  It utilizes the ImGui framework as well as additional ImGui extensions such as the Node Editor.

## Example Images

**Figure 1:** MaterialX Graph Editor with procedural marble example

![MaterialX Graph Editor with procedural marble example](https://github.com/AcademySoftwareFoundation/MaterialX/raw/main/documents/Images/MaterialXGraphEditor_Marble.png)

## Building the MaterialX Graph Editor
Select the `MATERIALX_BUILD_GRAPH_EDITOR` option in CMake to build the MaterialX Graph Editor.  Installation will copy the **MaterialXGraphEditor** executable to a `/bin` directory within the selected install folder.

## OSL testrender Render Backend

The Graph Editor can preview materials with the CPU path tracer from
OpenShadingLanguage's `testrender` application.  This backend uses the
MaterialX OSL shader generator, compiles the generated shader in-process with
`liboslcomp`, and renders it with the reusable `libtestrender` core.

Enable it with:

```
cmake -S . -B build \
  -DMATERIALX_BUILD_GRAPH_EDITOR=ON \
  -DMATERIALX_BUILD_RENDER_OSL_TESTRENDER=ON \
  -DOSL_DIR=/path/to/OSL/lib/cmake/OSL
cmake --build build --config Release
```

The OSL installation must be configured with `-DOSL_BUILD_TESTRENDER_LIB=ON`
and installed.  That option installs the `OSL::libtestrender` CMake target and
`include/OSL/testrender.h`.  For a library-only OSL build without the testrender
executable or test suite:

```
cmake -S OpenShadingLanguage -B osl-build \
  -DOSL_BUILD_TESTRENDER_LIB=ON \
  -DOSL_BUILD_TESTS=OFF \
  -DCMAKE_INSTALL_PREFIX=/path/to/OSL
cmake --build osl-build --target install
```

Without `OSL_BUILD_TESTRENDER_LIB=ON`, `find_package(OSL)` still succeeds but
the `OSL::libtestrender` target and testrender header are not installed.  Then
configure MaterialX with:

```
cmake -S . -B build \
  -DMATERIALX_BUILD_GRAPH_EDITOR=ON \
  -DMATERIALX_BUILD_RENDER_OSL_TESTRENDER=ON \
  -DOSL_DIR=/path/to/OSL/lib/cmake/OSL
```

If OpenImageIO is not in the default search path, pass
`-DOpenImageIO_DIR=/path/to/OpenImageIO/lib/cmake/OpenImageIO`.  A static OSL
build also requires pugixml at configure time.  A shared OSL install only needs
the pugixml runtime library, but if pugixml lives in a non-standard prefix,
pass `-Dpugixml_DIR=/path/to/pugixml/lib/cmake/pugixml` so the build can link
and bundle it.

### Embedding OSL

Instead of pointing at an installed OSL package, the build can compile OSL as
part of the MaterialX build:

```
cmake -S . -B build \
  -DMATERIALX_BUILD_GRAPH_EDITOR=ON \
  -DMATERIALX_BUILD_RENDER_OSL_TESTRENDER=ON \
  -DMATERIALX_FETCH_OSL=ON
```

`MATERIALX_FETCH_OSL` uses `FetchContent` with
`MATERIALX_OSL_GIT_REPOSITORY` / `MATERIALX_OSL_GIT_TAG`.  The defaults fetch
the `testrender-library` branch of the
[OpenShadingLanguage fork](https://github.com/sg3-141-592/OpenShadingLanguage),
which contains the reusable `libtestrender` changes.  Override the repository
and tag to use a different checkout, or pin the tag to a commit hash for a
reproducible build.  To use an existing source tree instead, set
`MATERIALX_OSL_SOURCE_DIR=/path/to/OpenShadingLanguage`.
Both modes set the OSL options needed by the preview backend (`libtestrender`
enabled, tests, plugins, Qt, and Python disabled) and build OSL as shared
libraries.  LLVM, Imath, OpenImageIO, pugixml, Bison, and Flex must still be
installed and discoverable; OSL does not bundle them.

If OpenImageIO or pugixml are not in the default CMake search path, pass their
package directories explicitly:

```
cmake -S . -B build \
  -DMATERIALX_BUILD_GRAPH_EDITOR=ON \
  -DMATERIALX_BUILD_RENDER_OSL_TESTRENDER=ON \
  -DMATERIALX_FETCH_OSL=ON \
  -DOpenImageIO_DIR=/path/to/OpenImageIO/lib/cmake/OpenImageIO \
  -Dpugixml_DIR=/path/to/pugixml/lib/cmake/pugixml
```

The same approach applies to LLVM, Imath, Bison, and Flex: point CMake at their
installation directories or executable paths if they are not found
automatically.

The runtime locates `stdosl.h` relative to the executable, so the install tree
can be moved.  `MATERIALX_OSL_SHADER_PATH` (or `OSL_ROOT`) can point at a
different OSL shader directory at run time.

### Relocatable release package

When `MATERIALX_OSL_BUNDLE_RUNTIME` is enabled (the default), the build copies
the entire OSL, OpenImageIO, pugixml, and LLVM runtime closure next to
`MaterialXGraphEditor` and uses `$ORIGIN` (`@loader_path` on macOS) rpaths.
The install target copies the same libraries into `<prefix>/bin`, and OSL's
standard shader headers are installed under `<prefix>/share/OSL/shaders`.
Window-system and GL client libraries are intentionally left to the host.

On macOS, dependencies that were linked with absolute install names must also
be rewritten to `@loader_path` with `install_name_tool`; the Linux and Windows
layouts do not need this extra step.

To build an archive that runs after being moved to another machine:

```
cmake -S . -B build-bundle \
  -DCMAKE_BUILD_TYPE=Release \
  -DMATERIALX_BUILD_GRAPH_EDITOR=ON \
  -DMATERIALX_FETCH_OSL=ON \
  -DMATERIALX_BUILD_RENDER_OSL_TESTRENDER=ON \
  -DMATERIALX_BUILD_TESTS=OFF
cmake --build build-bundle
scripts/package-graph-editor.sh build-bundle dist/MaterialXGraphEditor-linux-$(uname -m).zip
```

The packaging script installs into a staging prefix, keeps only the runtime
layout, verifies that `ldd` reports no unresolved libraries, and produces a
zip that can be published as a GitHub release asset.  Set
`MATERIALX_STRIP_RUNTIME=1` to strip the binaries and bundled libraries before
archiving.

The archive includes shared libraries from the build machine, such as LLVM,
OpenImageIO and OpenEXR.  Before distributing it, collect the license texts of
these libraries, and of any libraries linked into them, in a directory and set
`MATERIALX_LICENSE_DIR` to its path.  The script copies the directory into the
archive as `licenses`.

Notes on this backend:

- It is a CPU path tracer and uses per-sample progressive rendering.  Each
  completed sample pass is uploaded to the render view, so the image refines
  while the renderer continues in the background.
- Denoising uses a `3x3` OpenImageIO median filter on the `Combined` pass,
  starting at the configured `Start Sample`.  The `Passes` control repeats the
  filter between 1 and 3 times (default 2).  Instead of replacing the whole
  image, the filtered result is blended only into pixels whose luminance is a
  strong positive outlier relative to the median, which suppresses bright
  fireflies while preserving most detail and highlights.  The `Outlier
  Threshold` control sets the luminance ratio above which a pixel is treated as
  an outlier (default 1.5); higher values are more conservative.  It only
  affects the displayed and captured frame, not the accumulated render result.
- It uses a constant screen color as the visible background.  When an HDRI
  environment map is available, it is used for scene lighting only and is not
  shown behind the object.  The `Lighting` menu scales the environment
  intensity and re-renders the scene lighting without changing the background.
  Unlike the GLSL backend, which pairs a `_split` HDRI with a directional light,
  this backend uses the original HDRI at an intensity of 1.0, matching the OSL
  render tests.
- `Combined`, `Albedo`, `Normal`, and `UV` display modes are available.
- `Max Samples` is exposed in the `Sampling` menu.
- The `testrender` backend links the OSL version selected by `OSL_DIR`, or the
  OSL version built by `MATERIALX_FETCH_OSL` / `MATERIALX_OSL_SOURCE_DIR`.
  Do not link it against a different OSL version than the one used by other
  backends in the same executable; OSL does not guarantee ABI compatibility
  across minor versions.

### Renderer Backend Architecture

The Graph Editor separates presentation from rendering:

- `RenderView` owns the document, camera interaction, render settings, ImGui presentation, and frame capture lifecycle.
- `RenderPipeline` is the renderer abstraction.  `GlslRenderPipeline` and `OslTestRenderPipeline` implement the backend-specific rendering, materials, framebuffers, and render sessions.
- `GraphEditorOslGenerator` provides the MaterialX-to-OSL generation path used by the testrender backend; backend-specific source fixups stay in the pipeline.
- `RenderCapabilities` and `RenderSettings` describe which controls a backend supports, so the Viewer menu is built from backend capabilities rather than backend-name checks.

To add a renderer, implement a new `RenderPipeline`, register it in `RenderView::getAvailableBackends()` and `RenderView::createPipeline()`, and advertise its supported passes and controls through `getCapabilities()`.  Backend-specific headers should stay out of `RenderView` and other common UI code.

## Summary of Graph Editor Features

1. **`Load Material`**: Load a material document in the MTLX format.
2. **`Save Material`**: Save out a graph as a material document in MTLX format.
3. **`New Material`**: Clear all information to set up for the creation of a new material
4. **`Node Property Editor`**: View or edit properties of the selected node.
5. **`Render View`**: View the rendered material.

## Buttons

To display a new material and graph, click the `Load Material` button and navigate to the [Materials/Examples](https://github.com/AcademySoftwareFoundation/MaterialX/tree/main/resources/Materials/Examples) folder, which contains a selection of materials in the MTLX format, and select a document to load.  The Graph Editor will display the graph hierarchy of the selected document for visualization and editing.

To save out changes to the graphs as MTLX files click the `Save Material` button.  This will save the position of the nodes in the graph for future use as well.

## Editor Window

The MaterialX document is displayed as nodes in the Editor window.  When a file is initially loaded the material node, surface shader node, and any enclosing nodegraphs will be displayed.  Double-clicking on a nodegraph, or any node defined as a subgraph, will display the contents of that graph.

The current graph hierarchy is displayed above the editor.  To back up and out of a subgraph click the `<` button to the left of the graph names.

Each node and nodegraph displays its name and pins for all of its inputs and outputs.  Nodes can be connected by clicking on the output pin of one node and connecting it to the input pin of another node, thus creating a link.  Links can only be created if the input and output pins have the same type, as designated by the color of the pin.  When a new link is created the material in the render view will automatically be updated.

Using the tab key on the editor allows the user to add a certain node by bringing up the `Add Node` pop-up.  The nodes are organized in the pop-up window based on their node group but a specific node can also be searched for by name.  To create a nodegraph select `Node Graph` in the `Add Node` popup and dive into the node in order to add nodes inside of it and populate it.

In order to connect to the nodegraph to a shader add output nodes inside the nodegraph then travel back up outside the nodegraph and connect the corresponding output pin to the surface shader.  By default, the nodegraph does not contain any output nodes or pins.

Another type of node present in the `Add Node` pop-up is the group, or background node.  This background node can be used to group specific nodes and label by them by dragging them on to the background node.

To search the editor window for a specific node use `CTRL` + `F` to bring up the search bar.

## Node Property Editor
When a node is selected in the graph, its information is displayed on the left-hand column in the `Node Property Editor`.  This editor displays the name of the node, its category, its inputs, the input name, types and values.  Inputs that are connected to other nodes will not display a value.

This is where a node's properties such as its name and input values can be adjusted.  When an input value is changed the material is automatically updated to reflect that change.  The node info button displays the `doc` string for the selected node and its inputs if they exist. This `doc` string is currently read only.

The show All Inputs checkbox displays all possible inputs for a node. With the box unchecked only inputs that have a connection or have had a value set will be shown. Only these inputs will be saved out when the graph is saved.

## Render View
Above the `Node Property Editor`, the `Render View` displays the current material on the Arnold Shader Ball.  If inside a subgraph it will display the material associated with that subgraph; otherwise it will display the output of the selected node.  It automatically updates when any changes are made to the graph.

To adjust the relative sizes of the Node Property Editor and Render View windows, drag the separator between these windows in the application. The render view window camera can be changed using the left or right mouse buttons to manipulate the shader ball.

## Keyboard Shortcuts

- `TAB`: Add Node Popup
- `Right Click`: pan along the editor
- `Double Click on Node`: Dive into node's subgraph if it has one
- `U`: Go up and out of a subgraph
- `F`: Frame selected node(s)
- `Ctrl + F` to search for a node in the editor by name
- `Ctrl/Cmd + C` for Copying Nodes
- `Ctrl/Cmd+X` for Cutting Nodes
- `Ctrl/Cmd+V` for Pasting Nodes
- `+` : Zoom in with the camera when mouse is over the Render View Window.
- `-` : Zoom out with the camera when mouse is over the Render View Window.

## Command-Line Options

The following are common command-line options for MaterialXGraphEditor, and a complete list can be displayed with the `--help` option.
- `--material [FILENAME]` : Specify the filename of the MTLX document to be displayed in the graph editor
- `--mesh [FILENAME]` : Specify the filename of the OBJ or glTF mesh to be displayed in the graph editor
- `--path [FILEPATH]` : Specify an additional data search path location (e.g. '/projects/MaterialX').  This absolute path will be queried when locating data libraries, XInclude references, and referenced images.
- `--library [FILEPATH]` : Specify an additional data library folder (e.g. 'vendorlib', 'studiolib').  This relative path will be appended to each location in the data search path when loading data libraries.
- `--captureFilename [FILENAME]` : Specify the filename to which the rendered frame should be written.  For the OSL testrender backend, the capture waits for the sample count given by `--samples`; if `--samples` is not specified, it captures after 16 samples.

## Known Limitations

- Creating new connections using the `channels` attribute of an input is not yet supported, though existing `channels` connections will be displayed in graphs.
- Assigning a new `colorspace` attribute to an input is not yet supported, though existing `colorspace` attributes on inputs will be respected by the render view.
