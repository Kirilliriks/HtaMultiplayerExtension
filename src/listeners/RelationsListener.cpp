// RelationsListener.cpp

#include "listeners/RelationsListener.h"

#include <cstdint>

bool RelationsListener::Start()
{
    return RegisterListener<&RelationsListener::OnToleranceChange>();
}

EventResult RelationsListener::OnToleranceChange(const ToleranceChangeEvent& event)
{
    if (event.kind == EngineProtocolToleranceChangeKind_Loaded)
    {
        loaded = true;
        return EventResult::Continue;
    }
    if (event.stage == EngineProtocolWorkshopServiceStage_Before)
    {
        if (!blocking)
        {
            return EventResult::Continue;
        }
        ++blocked;
        return EventResult::Block;
    }
    changed.push_back({static_cast<std::int16_t>(event.belong1), static_cast<std::int16_t>(event.belong2),
                       event.tolerance});
    return EventResult::Continue;
}
