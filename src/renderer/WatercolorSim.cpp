#include "WatercolorSim.h"
#include "Image_Output.h"
#include "KubelkaMunk.h"
#include "TextureGenerator.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <glm/glm.hpp>

// waterCapacity goes from minWaterCapacity where the paper is lowest to maxWaterCapacity where it is highest
// the two limits are from Curtis et al. (1997), which gives no values for them
const float minWaterCapacity = 0.2f; // chosen by testing
const float maxWaterCapacity = 1.0f; // chosen by testing

// the paper of a cell is nearly full while its waterInPaper is above this share of its waterCapacity
// a cell with nearly full paper counts as wet even without waterOnPaper, and passes water on to its neighbors
// the threshold is from Curtis et al. (1997), which gives no value for it
const float wetThreshold = 0.8f; // chosen by testing

const std::vector<SimPigment> &simPigments()
{
    // three of the 12 pigments of Curtis et al. (1997), with their density, staining, and granulation
    // any two of them mix to a clear color: green, orange, or violet
    static const std::vector<SimPigment> pigments = {
        {"Cerulean Blue", 0.01f, 1.0f, 0.31f},
        {"Hansa Yellow", 0.06f, 1.0f, 0.08f},
        {"Quinacridone Rose", 0.02f, 5.5f, 0.81f},
    };
    return pigments;
}

WatercolorSim::WatercolorSim(int w, int h)
{
    width = w;
    height = h;

    int size = width * height;
    paperHeight.assign(size, 0.0f);
    wetMask.assign(size, 0);
    pressure.assign(size, 0.0f);
    const size_t pigmentCount = simPigments().size();
    pigmentWater.assign(pigmentCount, std::vector<float>(size, 0.0f));
    pigmentPaper.assign(pigmentCount, std::vector<float>(size, 0.0f));
    pigmentIsPainted.assign(pigmentCount, false);
    waterOnPaper.assign(size, 0.0f);
    waterInPaper.assign(size, 0.0f);
    u.assign((width + 1) * height, 0.0f);
    v.assign(width * (height + 1), 0.0f);
}

void WatercolorSim::makePaper()
{
    // same paper texture as the overlay in the stylistic method
    float **paper = createPaperTexture(width, height);
    for (int j = 0; j < height; j++)
    {
        for (int i = 0; i < width; i++)
            paperHeight[j * width + i] = paper[j][i];
    }

    for (int y = 0; y < height; y++)
        free(paper[y]);
    free(paper);
}

void WatercolorSim::paintCircle(float centerX, float centerY, float radius, float water, float pigment,
                                int pigmentIndex)
{
    if (pigmentIndex < 0 || pigmentIndex >= static_cast<int>(simPigments().size()))
        throw std::out_of_range("paintCircle: simPigments() has no pigment with this index");
    if (pigment > 0.0f)
        pigmentIsPainted[pigmentIndex] = true;

    for (int j = 0; j < height; j++)
    {
        for (int i = 0; i < width; i++)
        {
            float dx = i - centerX;
            float dy = j - centerY;
            if (dx * dx + dy * dy > radius * radius)
                continue;

            int k = j * width + i;
            wetMask[k] = 1;
            pressure[k] += water;
            // a stroke fills the water with its pigment up to 1, a drop of clean water leaves the pigments as they are
            if (pigment > 0.0f)
                pigmentWater[pigmentIndex][k] = std::min(1.0f, pigmentWater[pigmentIndex][k] + pigment);
            // pressure makes the water flow, waterOnPaper is how much of it there is
            waterOnPaper[k] += water;
        }
    }
}

std::vector<Pixel> WatercolorSim::imagePixels() const
{
    std::vector<Pixel> pixels(width * height);
    glm::vec3 paperColor(0.96f, 0.94f, 0.88f);
    const size_t pigmentCount = simPigments().size();
    std::vector<Pigment> pigments;
    for (const SimPigment &simPigment : simPigments())
        pigments.push_back(pigmentFromName(simPigment.name));

    for (int k = 0; k < width * height; k++)
    {
        glm::vec3 paper = paperColor * (0.88f + 0.12f * paperHeight[k]);
        // paper that holds water is darker: by 10% while water stands on it, and by less as the water in it evaporates
        float wetness = waterOnPaper[k] > 0.0f ? 1.0f : waterInPaper[k] / waterCapacity(k);
        paper *= 1.0f - 0.1f * wetness;
        // all pigments of the cell mixed in one layer over the paper, the amount of each = floating + settled pigment
        std::vector<Layer> parts;
        for (size_t p = 0; p < pigmentCount; p++)
        {
            float amount = pigmentWater[p][k] + pigmentPaper[p][k];
            if (amount > 0.0f)
                parts.push_back({pigments[p], amount});
        }
        glm::vec3 color = parts.empty() ? paper : colorFromLayers({layerFromMix(parts)}, paper);
        pixels[k] = Pixel_Color(color);
    }

    return pixels;
}

void WatercolorSim::saveImage(const std::string &filename)
{
    const auto pixels = imagePixels();
    Dump_ppm(pixels.data(), width, height, filename);
}

void WatercolorSim::saveDebugImages(const std::string &folder)
{
    // paper height and wet mask in grayscale
    std::vector<Pixel> paper(width * height);
    std::vector<Pixel> wet(width * height);
    for (int k = 0; k < width * height; k++)
    {
        paper[k] = Pixel_Color(glm::vec3(paperHeight[k]));
        wet[k] = Pixel_Color(glm::vec3(static_cast<float>(wetMask[k])));
    }

    Dump_ppm(paper.data(), width, height, folder + "/paper.ppm");
    Dump_ppm(wet.data(), width, height, folder + "/wet.ppm");
}

float WatercolorSim::totalPigment()
{
    float total = 0.0f;
    for (size_t p = 0; p < pigmentWater.size(); p++)
    {
        for (int k = 0; k < width * height; k++)
            total += pigmentWater[p][k] + pigmentPaper[p][k];
    }
    return total;
}

float WatercolorSim::uAt(int i, int j)
{
    if (i < 0 || i > width || j < 0 || j >= height)
        return 0.0f;
    return u[j * (width + 1) + i];
}

float WatercolorSim::vAt(int i, int j)
{
    if (i < 0 || i >= width || j < 0 || j > height)
        return 0.0f;
    return v[j * width + i];
}

float WatercolorSim::waterCapacity(int k) const
{
    return paperHeight[k] * (maxWaterCapacity - minWaterCapacity) + minWaterCapacity;
}

bool WatercolorSim::paperIsNearlyFull(int k) const
{
    return waterInPaper[k] > wetThreshold * waterCapacity(k);
}

float WatercolorSim::maxSpeed()
{
    float fastest = 0.0f;
    for (float value : u)
        fastest = std::max(fastest, std::fabs(value));
    for (float value : v)
        fastest = std::max(fastest, std::fabs(value));
    return fastest;
}

void WatercolorSim::enforceBoundaries()
{
    // water can only cross an edge if the cells on both sides are wet
    for (int j = 0; j < height; j++)
    {
        for (int i = 0; i <= width; i++)
        {
            if (i == 0 || i == width || wetMask[j * width + i - 1] == 0 ||
                wetMask[j * width + i] == 0)
                u[j * (width + 1) + i] = 0.0f;
        }
    }
    for (int j = 0; j <= height; j++)
    {
        for (int i = 0; i < width; i++)
        {
            if (j == 0 || j == height || wetMask[(j - 1) * width + i] == 0 ||
                wetMask[j * width + i] == 0)
                v[j * width + i] = 0.0f;
        }
    }
}

void WatercolorSim::step()
{
    updateVelocities();
    relaxDivergence();
    flowOutward();
    movePigment();
    moveWaterOnPaper();
    transferPigment();
    absorbWater();
    diffuseWater();
    evaporateWater();
}

void WatercolorSim::updateVelocities()
{
    const float mu = 0.1f;     // viscosity
    const float kappa = 0.01f; // viscous drag

    // water runs downhill on the paper
    for (int j = 0; j < height; j++)
    {
        for (int i = 1; i < width; i++)
            u[j * (width + 1) + i] -= paperHeight[j * width + i] - paperHeight[j * width + i - 1];
    }
    for (int j = 1; j < height; j++)
    {
        for (int i = 0; i < width; i++)
            v[j * width + i] -= paperHeight[j * width + i] - paperHeight[(j - 1) * width + i];
    }
    enforceBoundaries();

    // split the step so water never moves more than one cell at a time
    int substeps = std::max(1, static_cast<int>(std::ceil(maxSpeed())));
    float dt = 1.0f / substeps;

    for (int s = 0; s < substeps; s++)
    {
        std::vector<float> newU = u;
        std::vector<float> newV = v;

        // u on the edge between cell (i - 1, j) and cell (i, j)
        for (int j = 0; j < height; j++)
        {
            for (int i = 1; i < width; i++)
            {
                int left = j * width + i - 1;
                int right = j * width + i;
                if (wetMask[left] == 0 || wetMask[right] == 0)
                    continue;

                float uLeft = (uAt(i - 1, j) + uAt(i, j)) / 2.0f;
                float uRight = (uAt(i, j) + uAt(i + 1, j)) / 2.0f;
                float uvBottom = ((uAt(i, j - 1) + uAt(i, j)) / 2.0f) *
                                 ((vAt(i - 1, j) + vAt(i, j)) / 2.0f);
                float uvTop = ((uAt(i, j) + uAt(i, j + 1)) / 2.0f) *
                              ((vAt(i - 1, j + 1) + vAt(i, j + 1)) / 2.0f);
                float a = uLeft * uLeft - uRight * uRight + uvBottom - uvTop;
                float b = uAt(i + 1, j) + uAt(i - 1, j) + uAt(i, j + 1) + uAt(i, j - 1) -
                          4.0f * uAt(i, j);

                float uHere = uAt(i, j);
                newU[j * (width + 1) + i] =
                    uHere + dt * (a + mu * b + pressure[left] - pressure[right] - kappa * uHere);
            }
        }

        // v on the edge between cell (i, j - 1) and cell (i, j)
        for (int j = 1; j < height; j++)
        {
            for (int i = 0; i < width; i++)
            {
                int below = (j - 1) * width + i;
                int above = j * width + i;
                if (wetMask[below] == 0 || wetMask[above] == 0)
                    continue;

                float vBelow = (vAt(i, j - 1) + vAt(i, j)) / 2.0f;
                float vAbove = (vAt(i, j) + vAt(i, j + 1)) / 2.0f;
                float uvLeft = ((vAt(i - 1, j) + vAt(i, j)) / 2.0f) *
                               ((uAt(i, j - 1) + uAt(i, j)) / 2.0f);
                float uvRight = ((vAt(i, j) + vAt(i + 1, j)) / 2.0f) *
                                ((uAt(i + 1, j - 1) + uAt(i + 1, j)) / 2.0f);
                float a = vBelow * vBelow - vAbove * vAbove + uvLeft - uvRight;
                float b = vAt(i + 1, j) + vAt(i - 1, j) + vAt(i, j + 1) + vAt(i, j - 1) -
                          4.0f * vAt(i, j);

                float vHere = vAt(i, j);
                newV[j * width + i] =
                    vHere + dt * (a + mu * b + pressure[below] - pressure[above] - kappa * vHere);
            }
        }

        u = newU;
        v = newV;
        enforceBoundaries();
    }
}

void WatercolorSim::relaxDivergence()
{
    const int maxIterations = 50; // N
    const float tolerance = 0.01f; // tau
    const float xi = 0.1f;

    for (int t = 0; t < maxIterations; t++)
    {
        std::vector<float> newU = u;
        std::vector<float> newV = v;
        float biggest = 0.0f;

        for (int j = 0; j < height; j++)
        {
            for (int i = 0; i < width; i++)
            {
                int k = j * width + i;
                if (wetMask[k] == 0)
                    continue;

                // more water leaving than coming in: slow the outflow and lower the pressure
                float outflow = uAt(i + 1, j) - uAt(i, j) + vAt(i, j + 1) - vAt(i, j);
                float delta = -xi * outflow;
                pressure[k] += delta;
                newU[j * (width + 1) + i + 1] += delta;
                newU[j * (width + 1) + i] -= delta;
                newV[(j + 1) * width + i] += delta;
                newV[j * width + i] -= delta;
                biggest = std::max(biggest, std::fabs(delta));
            }
        }

        u = newU;
        v = newV;
        enforceBoundaries();
        if (biggest <= tolerance)
            break;
    }
}

std::vector<float> WatercolorSim::blurWetMask()
{
    // gaussian blur, about K = 10 cells wide, done on rows then on columns
    const int radius = 5;
    const float sigma = 2.5f;
    float weights[2 * radius + 1];
    float total = 0.0f;
    for (int d = -radius; d <= radius; d++)
    {
        weights[d + radius] = std::exp(-(d * d) / (2.0f * sigma * sigma));
        total += weights[d + radius];
    }
    for (int d = 0; d < 2 * radius + 1; d++)
        weights[d] /= total;

    std::vector<float> rows(width * height, 0.0f);
    for (int j = 0; j < height; j++)
    {
        for (int i = 0; i < width; i++)
        {
            float sum = 0.0f;
            for (int d = -radius; d <= radius; d++)
            {
                int ni = i + d;
                if (ni >= 0 && ni < width)
                    sum += weights[d + radius] * wetMask[j * width + ni];
            }
            rows[j * width + i] = sum;
        }
    }

    std::vector<float> blurred(width * height, 0.0f);
    for (int j = 0; j < height; j++)
    {
        for (int i = 0; i < width; i++)
        {
            float sum = 0.0f;
            for (int d = -radius; d <= radius; d++)
            {
                int nj = j + d;
                if (nj >= 0 && nj < height)
                    sum += weights[d + radius] * rows[nj * width + i];
            }
            blurred[j * width + i] = sum;
        }
    }
    return blurred;
}

void WatercolorSim::flowOutward()
{
    // lower the pressure near the edge of the wet area so water flows outward (edge darkening)
    const float eta = 0.02f; // the paper uses 0.01 to 0.05
    std::vector<float> blurred = blurWetMask();
    for (int k = 0; k < width * height; k++)
        pressure[k] -= eta * (1.0f - blurred[k]) * wetMask[k];
}

void WatercolorSim::carryWithFlow(std::vector<float> &amount)
{
    int substeps = std::max(1, static_cast<int>(std::ceil(maxSpeed())));
    float dt = 1.0f / substeps;

    for (int s = 0; s < substeps; s++)
    {
        std::vector<float> moved = amount;
        for (int j = 0; j < height; j++)
        {
            for (int i = 0; i < width; i++)
            {
                int k = j * width + i;
                if (wetMask[k] == 0)
                    continue;

                // send a share of the amount to each neighbor that water is flowing toward
                float here = amount[k];
                float toRight = dt * std::max(0.0f, uAt(i + 1, j)) * here;
                float toLeft = dt * std::max(0.0f, -uAt(i, j)) * here;
                float toTop = dt * std::max(0.0f, vAt(i, j + 1)) * here;
                float toBottom = dt * std::max(0.0f, -vAt(i, j)) * here;

                moved[k] -= toRight + toLeft + toTop + toBottom;
                if (i + 1 < width)
                    moved[k + 1] += toRight;
                if (i > 0)
                    moved[k - 1] += toLeft;
                if (j + 1 < height)
                    moved[k + width] += toTop;
                if (j > 0)
                    moved[k - width] += toBottom;
            }
        }
        amount = moved;
    }
}

void WatercolorSim::movePigment()
{
    for (size_t p = 0; p < pigmentWater.size(); p++)
    {
        if (pigmentIsPainted[p])
            carryWithFlow(pigmentWater[p]);
    }
}

void WatercolorSim::moveWaterOnPaper()
{
    // not in Curtis et al. (1997), which keeps track of the pressure and speed of the water but not of its amount
    carryWithFlow(waterOnPaper);
}

void WatercolorSim::transferPigment()
{
    for (size_t p = 0; p < pigmentWater.size(); p++)
    {
        if (pigmentIsPainted[p])
            settleAndLift(pigmentWater[p], pigmentPaper[p], simPigments()[p]);
    }
}

void WatercolorSim::settleAndLift(std::vector<float> &inWater, std::vector<float> &onPaper,
                                  const SimPigment &pigment)
{
    // pigment settles from the water onto the paper, and is lifted back into the water (Curtis et al. 1997)
    const float density = pigment.density;
    const float staining = pigment.staining;
    const float granulation = pigment.granulation;

    for (int k = 0; k < width * height; k++)
    {
        if (wetMask[k] == 0)
            continue;

        float h = paperHeight[k];
        float down = inWater[k] * (1.0f - h * granulation) * density;
        float up = onPaper[k] * (1.0f + (h - 1.0f) * granulation) * density / staining;
        // neither layer can hold more than 1
        if (onPaper[k] + down > 1.0f)
            down = std::max(0.0f, 1.0f - onPaper[k]);
        if (inWater[k] + up > 1.0f)
            up = std::max(0.0f, 1.0f - inWater[k]);

        onPaper[k] += down - up;
        inWater[k] += up - down;
    }
}

void WatercolorSim::absorbWater()
{
    // the paper of every wet cell soaks up waterOnPaper until its waterInPaper reaches waterCapacity
    // from Curtis et al. (1997), except that the water soaked up is taken out of waterOnPaper
    // absorption is the most a cell soaks up in one step, Curtis et al. (1997) gives no value for it
    const float absorption = 0.1f; // chosen by testing

    for (int k = 0; k < width * height; k++)
    {
        if (wetMask[k] == 0)
            continue;

        float roomInPaper = waterCapacity(k) - waterInPaper[k];
        float amount = std::max(0.0f, std::min({absorption, roomInPaper, waterOnPaper[k]}));
        waterOnPaper[k] -= amount;
        waterInPaper[k] += amount;
    }
}

void WatercolorSim::diffuseWater()
{
    // waterInPaper spreads from a cell to those of its four neighbors that hold less of it
    // a cell gives water only while its paper is nearly full, and receives it only while its waterInPaper is above
    // minToReceive, so water does not spread into dry paper
    // from Curtis et al. (1997), which gives no value for minToReceive
    const float minToReceive = 0.1f; // chosen by testing

    const int neighborX[4] = {1, -1, 0, 0};
    const int neighborY[4] = {0, 0, 1, -1};
    std::vector<float> spread = waterInPaper;
    for (int j = 0; j < height; j++)
    {
        for (int i = 0; i < width; i++)
        {
            int k = j * width + i;
            if (!paperIsNearlyFull(k))
                continue;

            for (int d = 0; d < 4; d++)
            {
                int ni = i + neighborX[d];
                int nj = j + neighborY[d];
                if (ni < 0 || ni >= width || nj < 0 || nj >= height)
                    continue;

                int n = nj * width + ni;
                if (waterInPaper[n] >= waterInPaper[k] || waterInPaper[n] <= minToReceive)
                    continue;

                // a quarter of the difference, but no more than the neighbor has room for
                float roomInNeighbor = waterCapacity(n) - waterInPaper[n];
                float amount = std::max(0.0f, std::min(waterInPaper[k] - waterInPaper[n], roomInNeighbor) / 4.0f);
                spread[k] -= amount;
                spread[n] += amount;
            }
        }
    }
    waterInPaper = spread;

    // a damp cell whose paper is now nearly full is wet again, so the wet area grows
    for (int k = 0; k < width * height; k++)
    {
        if (paperIsNearlyFull(k))
            wetMask[k] = 1;
    }
}

void WatercolorSim::evaporateWater()
{
    // Curtis et al. (1997) has no drying step
    // each step a cell loses some waterOnPaper, or, once that is gone, some waterInPaper
    // one unit of water takes this many steps to evaporate, and smaller values dry faster
    const int stepsToEvaporateOnPaper = 200; // chosen by testing
    const int stepsToEvaporateInPaper = 300; // chosen by testing
    // waterOnPaper deeper than filmDepth evaporates faster, in proportion to its depth,
    // as if it had spread out into a film of that depth over a larger area
    const float filmDepth = 0.2f; // chosen by testing

    for (int k = 0; k < width * height; k++)
    {
        if (waterOnPaper[k] > 0.0f)
        {
            float area = std::max(1.0f, waterOnPaper[k] / filmDepth);
            waterOnPaper[k] = std::max(0.0f, waterOnPaper[k] - area / stepsToEvaporateOnPaper);
        }
        else
        {
            waterInPaper[k] = std::max(0.0f, waterInPaper[k] - 1.0f / stepsToEvaporateInPaper);
        }

        bool stillWet = waterOnPaper[k] > 0.0f || paperIsNearlyFull(k);
        if (wetMask[k] == 0 || stillWet)
            continue;

        // the cell turns from wet to damp: it leaves the wet area, so enforceBoundaries() stops water flowing into it,
        // and the pigment still floating settles on the paper
        wetMask[k] = 0;
        pressure[k] = 0.0f;
        for (size_t p = 0; p < pigmentWater.size(); p++)
        {
            pigmentPaper[p][k] += pigmentWater[p][k];
            pigmentWater[p][k] = 0.0f;
        }
    }
}

void runWatercolorSimDemo()
{
    WatercolorSim sim(256, 256);
    sim.makePaper();
    sim.paintCircle(128.0f, 128.0f, 60.0f, 1.0f, 0.5f);

    std::cout << "Total pigment: " << sim.totalPigment() << '\n';
    sim.saveDebugImages("screenshots/sim");
    sim.saveImage("screenshots/sim/step000.ppm");

    for (int step = 1; step <= 100; step++)
    {
        sim.step();
        if (step % 20 == 0)
        {
            char filename[64];
            snprintf(filename, sizeof(filename), "screenshots/sim/step%03d.ppm", step);
            sim.saveImage(filename);
            std::cout << "Step " << step << ", total pigment: " << sim.totalPigment() << '\n';
        }
    }
}
