# OUT OF PLACE

**“It was always like this. Wasn’t it?”**

Out of Place is a first-person psychological horror vertical slice developed in Unreal Engine 5.5 for the Games Development module.

The experience takes place inside an ordinary house where familiar objects and environments can become abnormal. The player explores and interacts with the environment while their sanity is affected by anomalies.

## Features

- First-person exploration
- Environmental interaction system
- Object inspection with rotation and scaling
- Inventory system
- Usable Medicine that restores sanity
- Sanity game-state system
- Sanity HUD
- Sanity-driven hallucination post-processing
- Door-based environmental anomaly

The wider anomaly system was designed to support multiple environmental changes, including objects moving, lighting changes and changes to familiar household objects. These represent the intended direction of the concept beyond the completed vertical slice.

## Controls

The project uses the Game Animation Sample movement framework alongside custom gameplay systems.

- WASD - Movement
- Mouse - Look
- Interaction controls are displayed through the in-game interface
- Inventory and inspection controls are available during their respective interactions

## Project Structure

My custom gameplay work is primarily located within:

`Content/HorrorMaster`

This contains systems developed for Out of Place, including interaction, inspection, inventory, anomalies, sanity, UI and post-processing functionality.

The project also contains the Game Animation Sample, Modern House environment and Modern Female Character assets used as foundations for the prototype.

## Running the Project

Engine version:

**Unreal Engine 5.5**

Open:

`OUTOFPLACE.uproject`

The main playable level is:

`Content/Modern_house/Levels/Modern_house`

## External Resources

External resources used in the project include:

- Epic Games Game Animation Sample
- Modern House environment
- Modern Female Character
- Tutorials and development references documented within the accompanying Design and Planning document

## Generative AI Disclosure

Generative AI was used as development assistance during the project.

Unreal Engine's Aura assistant was used to support Blueprint implementation, debugging and repetitive development tasks under my direction.

ChatGPT was used to support planning, troubleshooting and document organisation.

The project concept, design decisions, interface design and final implementation choices were my own.

## Project Scope

Out of Place was developed as a vertical slice rather than a complete game. The project demonstrates the core interaction, inventory, sanity and psychological-horror systems while establishing the intended direction for a larger anomaly system.
