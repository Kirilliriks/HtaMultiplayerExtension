// Overloaded.h
//
// One callable made of several lambdas, for std::visit over a Message or a SceneEvent: each lambda takes the packets
// it handles, and a generic one (const auto&) the rest.

#pragma once

template <class... Handlers>
struct Overloaded : Handlers...
{
    using Handlers::operator()...;
};
template <class... Handlers>
Overloaded(Handlers...) -> Overloaded<Handlers...>;
