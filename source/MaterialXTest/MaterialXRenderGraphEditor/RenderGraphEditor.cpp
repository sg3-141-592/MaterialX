//
// Copyright Contributors to the MaterialX Project
// SPDX-License-Identifier: Apache-2.0
//

#include <MaterialXTest/External/Catch/catch.hpp>
#include <MaterialXTest/MaterialXRender/RenderUtil.h>

#include <MaterialXGraphEditor/GraphEditorOslGenerator.h>

#include <MaterialXGenOsl/OslShaderGenerator.h>

#include <MaterialXGenShader/Util.h>

#include <MaterialXRender/CgltfLoader.h>
#include <MaterialXRender/GeometryHandler.h>
#include <MaterialXRender/Image.h>
#include <MaterialXRender/StbImageLoader.h>
#include <MaterialXRender/TinyObjLoader.h>
#include <MaterialXRender/Util.h>
#if defined(MATERIALX_BUILD_OIIO)
    #include <MaterialXRender/OiioImageLoader.h>
#endif

#include <MaterialXFormat/Util.h>

#include <OSL/testrender.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <vector>

#ifndef MATERIALX_GRAPHEDITOR_STDOSL_PATH
    #define MATERIALX_GRAPHEDITOR_STDOSL_PATH ""
#endif

namespace mx = MaterialX;

namespace
{

// Mirror the scene template used by the OSL test suite: a unit sphere at the
// origin viewed from (0, 0, 3) with a conventional 45-degree field of view.
const float TESTRENDER_CAMERA_DISTANCE = 3.0f;
const float TESTRENDER_CAMERA_FOV = 45.0f;
const int TESTRENDER_REFERENCE_SAMPLES = 256;
const int TESTRENDER_PREVIEW_SAMPLES = 4;

std::string findStdOslPath()
{
    std::vector<mx::FilePath> searchDirs;

    const std::string compiledPath(MATERIALX_GRAPHEDITOR_STDOSL_PATH);
    if (!compiledPath.empty())
    {
        mx::FilePath candidate(compiledPath);
        if (candidate.exists())
        {
            return candidate.asString();
        }
    }

    const char* shaderPath = std::getenv("MATERIALX_OSL_SHADER_PATH");
    if (shaderPath && *shaderPath)
    {
        searchDirs.emplace_back(shaderPath);
    }
    for (const char* envName : { "OSL_SHADER_PATH", "OSLHOME", "OSL_ROOT", "OSL_ROOT_DIR" })
    {
        const char* value = std::getenv(envName);
        if (!value || !*value)
        {
            continue;
        }
        const mx::FilePath root(value);
        searchDirs.push_back(root);
        searchDirs.push_back(root / "share" / "OSL" / "shaders");
        searchDirs.push_back(root / "share" / "shaders");
    }

    try
    {
        const mx::FilePath moduleDir = mx::FilePath::getModulePath();
        searchDirs.push_back(moduleDir / "shaders");
        searchDirs.push_back(moduleDir / "share" / "OSL" / "shaders");
        searchDirs.push_back(moduleDir / ".." / "share" / "OSL" / "shaders");
        searchDirs.push_back(moduleDir / ".." / "share" / "shaders");
    }
    catch (const std::exception&)
    {
    }

    for (const mx::FilePath& dir : searchDirs)
    {
        const mx::FilePath candidate = dir / "stdosl.h";
        if (candidate.exists())
        {
            return candidate.asString();
        }
    }
    return {};
}

void appendSphere(OSL::TestRenderMesh& mesh)
{
    const int segments = 64;
    const int rings = 32;
    const float pi = std::acos(-1.0f);
    const float radius = 1.0f;

    mesh = OSL::TestRenderMesh();

    for (int y = 0; y <= rings; ++y)
    {
        const float v = (float) y / (float) rings;
        for (int x = 0; x <= segments; ++x)
        {
            const float u = (float) x / (float) segments;
            const float theta = u * 2.0f * pi;
            const float phi = v * pi;
            const float sinPhi = std::sin(phi);
            const float cosPhi = std::cos(phi);
            const float sinTheta = std::sin(theta);
            const float cosTheta = std::cos(theta);

            const float nx = sinPhi * cosTheta;
            const float ny = cosPhi;
            const float nz = sinPhi * sinTheta;

            mesh.positions.insert(mesh.positions.end(),
                                  { radius * nx, radius * ny, radius * nz });
            mesh.normals.insert(mesh.normals.end(), { nx, ny, nz });
            mesh.texcoords.insert(mesh.texcoords.end(), { u, 1.0f - v });
        }
    }

    const int rowStride = segments + 1;
    for (int y = 0; y < rings; ++y)
    {
        for (int x = 0; x < segments; ++x)
        {
            const int a = y * rowStride + x;
            const int b = a + rowStride;
            mesh.triangles.insert(mesh.triangles.end(),
                                  { a, b, a + 1, a + 1, b, b + 1 });
        }
    }
}

bool buildMesh(OSL::TestRenderMesh& mesh, const mx::FilePath& meshFilename)
{
    mesh = OSL::TestRenderMesh();
    if (meshFilename.isEmpty() || !meshFilename.exists())
    {
        appendSphere(mesh);
        return true;
    }

    mx::GeometryHandlerPtr geometryHandler = mx::GeometryHandler::create();
    geometryHandler->addLoader(mx::TinyObjLoader::create());
    geometryHandler->addLoader(mx::CgltfLoader::create());
    if (!geometryHandler->loadGeometry(meshFilename) || geometryHandler->getMeshes().empty())
    {
        appendSphere(mesh);
        return true;
    }

    // Normalize the geometry to the same unit-sphere framing used by the
    // testrender scene template.
    const mx::Vector3 boxMax = geometryHandler->getMaximumBounds();
    const mx::Vector3 boxMin = geometryHandler->getMinimumBounds();
    const mx::Vector3 sphereCenter = (boxMax + boxMin) * 0.5f;
    const float radius = (sphereCenter - boxMin).getMagnitude();
    const float scale = (radius > 0.0f) ? (2.0f / radius) : 1.0f;

    for (const mx::MeshPtr& sourceMesh : geometryHandler->getMeshes())
    {
        mx::MeshStreamPtr positionStream =
            sourceMesh->getStream(mx::MeshStream::POSITION_ATTRIBUTE, 0);
        if (!positionStream)
        {
            continue;
        }

        mx::MeshStreamPtr normalStream =
            sourceMesh->getStream(mx::MeshStream::NORMAL_ATTRIBUTE, 0);
        mx::MeshStreamPtr texcoordStream =
            sourceMesh->getStream(mx::MeshStream::TEXCOORD_ATTRIBUTE, 0);

        const size_t vertexOffset = mesh.positions.size() / 3;
        const mx::MeshFloatBuffer& positionData = positionStream->getData();
        const size_t vertexCount = positionStream->getSize();
        for (size_t i = 0; i < vertexCount; ++i)
        {
            mesh.positions.insert(mesh.positions.end(),
                                  { (positionData[i * 3 + 0] - sphereCenter[0]) * scale,
                                    (positionData[i * 3 + 1] - sphereCenter[1]) * scale,
                                    (positionData[i * 3 + 2] - sphereCenter[2]) * scale });
        }

        if (normalStream && normalStream->getSize() == vertexCount)
        {
            const mx::MeshFloatBuffer& normalData = normalStream->getData();
            for (size_t i = 0; i < vertexCount; ++i)
            {
                mesh.normals.insert(mesh.normals.end(),
                                    { normalData[i * 3 + 0],
                                      normalData[i * 3 + 1],
                                      normalData[i * 3 + 2] });
            }
        }
        else
        {
            for (size_t i = 0; i < vertexCount; ++i)
            {
                mesh.normals.insert(mesh.normals.end(), { 0.0f, 0.0f, 1.0f });
            }
        }

        if (texcoordStream && texcoordStream->getSize() == vertexCount)
        {
            const mx::MeshFloatBuffer& texcoordData = texcoordStream->getData();
            for (size_t i = 0; i < vertexCount; ++i)
            {
                mesh.texcoords.insert(mesh.texcoords.end(),
                                      { texcoordData[i * 2 + 0],
                                        texcoordData[i * 2 + 1] });
            }
        }
        else
        {
            for (size_t i = 0; i < vertexCount; ++i)
            {
                mesh.texcoords.insert(mesh.texcoords.end(), { 0.0f, 0.0f });
            }
        }

        for (size_t partIndex = 0; partIndex < sourceMesh->getPartitionCount(); ++partIndex)
        {
            mx::MeshPartitionPtr part = sourceMesh->getPartition(partIndex);
            for (uint32_t index : part->getIndices())
            {
                mesh.triangles.push_back((int) (index + vertexOffset));
            }
        }
    }

    if (mesh.positions.empty() || mesh.triangles.empty())
    {
        appendSphere(mesh);
    }
    return true;
}

// Save the linear session frame as an sRGB PNG, matching the capture path used
// by the graph editor's testrender backend.
bool saveFrame(const mx::FilePath& filePath,
               const std::vector<float>& frame,
               int width,
               int height,
               mx::ImageHandlerPtr imageHandler)
{
    if (!imageHandler || width <= 0 || height <= 0 ||
        frame.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 3)
    {
        return false;
    }

    mx::ImagePtr image = mx::Image::create(static_cast<unsigned int>(width),
                                           static_cast<unsigned int>(height), 4,
                                           mx::Image::BaseType::UINT8);
    image->createResourceBuffer();
    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            const size_t sourceIndex =
                (static_cast<size_t>(y) * static_cast<size_t>(width) +
                 static_cast<size_t>(x)) *
                3;
            mx::Color4 color;
            for (int c = 0; c < 3; ++c)
            {
                color[c] = std::isfinite(frame[sourceIndex + c])
                               ? std::clamp(frame[sourceIndex + c], 0.0f, 1.0f)
                               : 0.0f;
            }
            const mx::Color3 srgb =
                mx::Color3(color[0], color[1], color[2]).linearToSrgb();
            color[0] = srgb[0];
            color[1] = srgb[1];
            color[2] = srgb[2];
            color[3] = 1.0f;
            image->setTexelColor(static_cast<unsigned int>(x),
                                 static_cast<unsigned int>(y), color);
        }
    }
    return imageHandler->saveImage(filePath, image, false);
}

} // anonymous namespace

class GraphEditorShaderRenderTester : public RenderUtil::ShaderRenderTester
{
  public:
    GraphEditorShaderRenderTester() :
        RenderUtil::ShaderRenderTester(mx::OslShaderGenerator::create())
    {
    }

    bool ranAnyElement() const
    {
        return _ranAnyElement;
    }

  protected:
    void createRenderer(std::ostream& log) override
    {
        _searchPath = mx::getDefaultDataSearchPath();
        _stdoslPath = findStdOslPath();

        _imageHandler = mx::ImageHandler::create(mx::StbImageLoader::create());
        _imageHandler->setSearchPath(_searchPath);
#if defined(MATERIALX_BUILD_OIIO)
        _imageHandler->addLoader(mx::OiioImageLoader::create());
#endif

        if (_stdoslPath.empty())
        {
            log << "GraphEditor render test: unable to locate stdosl.h" << std::endl;
        }
        REQUIRE(_imageHandler);
    }

    RenderUtil::RenderProfileResult runRenderer(
        const RenderUtil::RenderSession& session,
        const RenderUtil::RenderItem& item,
        mx::GenContext& /*context*/) override
    {
        RenderUtil::RenderProfileResult result;
        const GenShaderUtil::TestSuiteOptions& testOptions = session.testOptions;
        std::ostream& log = session.log;

        mx::DocumentPtr doc = item.document;
        mx::TypedElementPtr element = item.element;
        const std::string& shaderName = item.shaderName;

        if (!doc || !element)
        {
            return result;
        }

        // The graph editor preview renders materials and surface shaders.  The
        // suite also contains non-shading validation outputs (math, procedural,
        // and similar), which are meaningful for shader-generation tests but
        // not for a material render comparison.
        if (!mx::elementRequiresShading(element))
        {
            log << "Skipping non-shading element: " << element->getNamePath()
                << std::endl;
            return result;
        }

        result.elementsTested = 1;
        _ranAnyElement = true;
        log << "------------ Run GraphEditor OSL validation with element: "
            << element->getNamePath() << "-------------------" << std::endl;

        mx::FileSearchPath searchPath = _searchPath;
        searchPath.append(item.imageSearchPath);

        GraphEditorOslGenerator generator(doc, searchPath);
        const GraphEditorOslGenerator::Result generated = generator.generate(element);
        if (!generated)
        {
            log << ">> GraphEditor OSL generation failed";
            if (!generator.getLastError().empty())
            {
                log << ": " << generator.getLastError();
            }
            log << std::endl;
            result.success = false;
            return result;
        }
        if (generated.outputType != "closure color")
        {
            log << "Skipping non-closure output: " << element->getNamePath()
                << " (" << generated.outputType << ")" << std::endl;
            return result;
        }

        mx::FilePath meshPath = testOptions.renderGeometry;
        if (meshPath.isEmpty())
        {
            meshPath = "sphere.obj";
        }
        if (!meshPath.isAbsolute())
        {
            meshPath = searchPath.find("resources/Geometry") / meshPath;
        }

        OSL::TestRenderMesh mesh;
        if (!buildMesh(mesh, meshPath))
        {
            log << ">> Failed to build mesh: " << meshPath.asString() << std::endl;
            result.success = false;
            return result;
        }

        OSL::TestRenderSettings renderSettings;
        renderSettings.maxBounces = 1000000;
        renderSettings.rrDepth = 5;
        renderSettings.noJitter = false;
        renderSettings.stdoslPath = _stdoslPath;
        renderSettings.textureSearchPath = searchPath.asString();
        renderSettings.shaderSearchPath = searchPath.asString();
        renderSettings.screenColor[0] = mx::DEFAULT_SCREEN_COLOR_LIN_REC709[0];
        renderSettings.screenColor[1] = mx::DEFAULT_SCREEN_COLOR_LIN_REC709[1];
        renderSettings.screenColor[2] = mx::DEFAULT_SCREEN_COLOR_LIN_REC709[2];

        if (!_stdoslPath.empty())
        {
            renderSettings.includePaths.push_back(
                mx::FilePath(_stdoslPath).getParentPath().asString());
        }
        mx::FilePath genOslIncludePath =
            searchPath.find("libraries/stdlib/genosl/include");
        if (!genOslIncludePath.isEmpty())
        {
            renderSettings.includePaths.push_back(genOslIncludePath.asString());
        }
        for (size_t i = 0; i < searchPath.size(); ++i)
        {
            renderSettings.includePaths.push_back(searchPath[i].asString());
        }

        OSL::TestRenderSession testSession;
        std::string error;
        if (!testSession.initialize(renderSettings, error))
        {
            log << ">> testrender session initialization failed: " << error << std::endl;
            result.success = false;
            return result;
        }
        if (!testSession.setScene(mesh, error))
        {
            log << ">> testrender setScene failed: " << error << std::endl;
            result.success = false;
            return result;
        }

        OSL::TestRenderCamera camera;
        camera.eye[0] = 0.0f;
        camera.eye[1] = 0.0f;
        camera.eye[2] = TESTRENDER_CAMERA_DISTANCE;
        camera.target[0] = 0.0f;
        camera.target[1] = 0.0f;
        camera.target[2] = 0.0f;
        camera.up[0] = 0.0f;
        camera.up[1] = 1.0f;
        camera.up[2] = 0.0f;
        camera.fov = TESTRENDER_CAMERA_FOV;
        camera.width = static_cast<int>(testOptions.renderSize[0]);
        camera.height = static_cast<int>(testOptions.renderSize[1]);
        if (!testSession.setCamera(camera, error))
        {
            log << ">> testrender setCamera failed: " << error << std::endl;
            result.success = false;
            return result;
        }

        mx::FilePath outputPath = item.outputPath;
        outputPath.createDirectory(true);

        if (!testSession.setMaterialFromOsl(generated.source, "material_0",
                                            generated.outputName, error))
        {
            std::ofstream shaderFile((outputPath / (shaderName + ".osl")).asString());
            shaderFile << generated.source;
            log << ">> testrender setMaterialFromOsl failed: " << error << std::endl;
            result.success = false;
            return result;
        }

        if (!testSession.setRenderPass("combined", error))
        {
            log << ">> testrender setRenderPass failed: " << error << std::endl;
            result.success = false;
            return result;
        }

        mx::FilePath envMap = searchPath.find(testOptions.radianceIBLPath);
        const std::string envMapPath = envMap.exists() ? envMap.asString() : std::string();
        if (!testSession.setEnvironmentMap(envMapPath, error))
        {
            log << ">> testrender setEnvironmentMap failed: " << error << std::endl;
            result.success = false;
            return result;
        }
        if (!testSession.setLightIntensity(1.0f, error))
        {
            log << ">> testrender setLightIntensity failed: " << error << std::endl;
            result.success = false;
            return result;
        }
        if (!testSession.prepare(error))
        {
            log << ">> testrender prepare failed: " << error << std::endl;
            result.success = false;
            return result;
        }

        const int samples = testOptions.enableReferenceQuality
                                ? TESTRENDER_REFERENCE_SAMPLES
                                : TESTRENDER_PREVIEW_SAMPLES;
        if (!testSession.renderSamples(samples, error))
        {
            log << ">> testrender renderSamples failed: " << error << std::endl;
            result.success = false;
            return result;
        }

        std::vector<float> frame;
        int frameWidth = 0;
        int frameHeight = 0;
        if (!testSession.copyFrame(frame, frameWidth, frameHeight))
        {
            log << ">> testrender copyFrame failed" << std::endl;
            result.success = false;
            return result;
        }

        mx::FilePath imagePath = outputPath / (shaderName + "_grapheditor.png");
        if (!saveFrame(imagePath, frame, frameWidth, frameHeight, _imageHandler))
        {
            log << ">> Failed to save image: " << imagePath.asString() << std::endl;
            result.success = false;
            return result;
        }
        log << "GraphEditor OSL image: " << imagePath.asString() << std::endl;

        return result;
    }

    bool saveImage(const mx::FilePath& filePath,
                   mx::ConstImagePtr image,
                   bool verticalFlip) const override
    {
        return _imageHandler && _imageHandler->saveImage(filePath, image, verticalFlip);
    }

    void addSkipFiles() override
    {
        RenderUtil::ShaderRenderTester::addSkipFiles();

        // The testrender library does not implement the Chiang hair closure.
        _skipFiles.insert("chiang_hair_bsdf.mtlx");
    }

    std::string getTestTarget() const override
    {
        return "grapheditor";
    }

  private:
    mx::FileSearchPath _searchPath;
    mx::ImageHandlerPtr _imageHandler;
    std::string _stdoslPath;
    bool _ranAnyElement = false;
};

TEST_CASE("Render: GraphEditor OSL TestSuite", "[rendergrapheditor]")
{
    mx::FileSearchPath searchPath = mx::getDefaultDataSearchPath();
    mx::FilePath optionsFilePath =
        searchPath.find("resources/Materials/TestSuite/_options.mtlx");
    if (optionsFilePath.isEmpty())
    {
        WARN("Could not find the TestSuite options file.");
        return;
    }
    if (findStdOslPath().empty())
    {
        WARN("Could not locate stdosl.h for the GraphEditor OSL render test.");
        return;
    }

    GraphEditorShaderRenderTester renderTester;
    const bool succeeded = renderTester.validate(optionsFilePath);
    if (renderTester.ranAnyElement())
    {
        CHECK(succeeded);
    }
}
