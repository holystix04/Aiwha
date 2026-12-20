#pragma once

#include <string>

// turns a material's vs.1.x and ps.1.x text into a glsl vertex and fragment program. false means a program uses
// something not handled. Macros holds the {NAME} blocks the vertex text pulls in; bit n of CubeStages marks stage n
// as a cubemap. bit n of OutInputs is set when the vertex program reads input register vN. the inputs are attributes
// a_i0 to a_i15; bit n of ColorInputs marks vN as a colour, swapped from d3d's byte order when u_half.w is 1.
// bAlphaTest adds the alpha test (u_aref) and its discard, which costs hidden surface removal for every draw.
bool TranslateHardwareShaderGlsl(const std::string& VertexText, const std::string& PixelText, const std::string& Macros, unsigned CubeStages,
    unsigned ColorInputs, bool bAlphaTest, std::string& OutVertex, std::string& OutFragment, unsigned& OutInputs);
