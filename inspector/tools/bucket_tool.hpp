// The paint bucket: a tap fills the area that the strokes around it close off together. All the
// work is done by Folio::FindArea and Folio::Fill.

#ifndef FOLIO_INSPECTOR_BUCKET_TOOL_HPP_
#define FOLIO_INSPECTOR_BUCKET_TOOL_HPP_

#include <memory>

#include "folio_sketch.hpp"
#include "inspector/page.hpp"
#include "inspector/tools/tool.hpp"

namespace Inspector {

class BucketTool : public Tool {
 private:
  Page& m_page;
  const Folio::InfillStyle& m_fill;
  Folio::RegionFillSettings m_settings;

  Folio::Point2D m_place;  // Where the pen is down
  const char* m_result = "Tap inside a closed area";
  Folio::FillRegion m_area;  // Of the last tap that searched for one
  double m_findMs = 0.0;
  std::weak_ptr<const PageStroke> m_onPage;  // The last area that was filled

  void FillAt(Folio::Point2D place);
  // Changes the fill at this place, or takes it away. Returns false if there is none.
  bool ChangeFillAt(Folio::Point2D place);

 public:
  BucketTool(Page& page, const Folio::InfillStyle& fill) : m_page(page), m_fill(fill) {}

  [[nodiscard]] const char* GetName() const override { return "Paint bucket"; }
  void Down(const Folio::StylusInputPoint& sample, double) override { m_place = sample; }
  void Move(const Folio::StylusInputPoint& sample) override { m_place = sample; }
  void Up() override { FillAt(m_place); }
  void Cancel() override {}
  void Draw(Screen& screen, Folio::Point2D pointer, double nowSec) override;

  void ShowSettings();
  void Redraw();  // Gives the last area the fill of now

  [[nodiscard]] const char* GetResult() const { return m_result; }
  [[nodiscard]] const Folio::FillRegion& GetArea() const { return m_area; }
  [[nodiscard]] double GetFindMs() const { return m_findMs; }
  // The last area. Nothing after it was undone or taken away.
  [[nodiscard]] std::shared_ptr<const PageStroke> GetLast() const { return m_onPage.lock(); }
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_BUCKET_TOOL_HPP_
