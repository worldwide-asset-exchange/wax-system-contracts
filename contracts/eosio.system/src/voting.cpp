#include <eosio/crypto.hpp>
#include <eosio/datastream.hpp>
#include <eosio/eosio.hpp>
#include <eosio/multi_index.hpp>
#include <eosio/permission.hpp>
#include <eosio/privileged.hpp>
#include <eosio/serialize.hpp>
#include <eosio/singleton.hpp>

#include <eosio.system/eosio.system.hpp>
#include <eosio.token/eosio.token.hpp>

#include <type_traits>
#include <limits>
#include <set>
#include <algorithm>
#include <cmath>

namespace eosiosystem {

   // Vote weights are doubles, and subtracting a recomputed weight can leave a small
   // negative residue where zero is meant (WCAP-SYS-2026-007). One rule for every site that
   // stores one: anything that is not a non-negative number becomes zero (NaN included).
   inline double non_negative_vote_weight( double v ) {
      return v >= 0 ? v : 0;
   }

   // How far one voter's share may exceed the total of all shares before its claim is refused.
   // Both are sums of rate * seconds kept as doubles; they agree to far better than this.
   static constexpr double voteshare_rounding_slack = 1.000001;

   using eosio::const_mem_fun;
   using eosio::current_time_point;
   using eosio::indexed_by;
   using eosio::microseconds;
   using eosio::singleton;
   using eosio::token;

   void system_contract::register_producer( const name& producer, const eosio::block_signing_authority& producer_authority, const std::string& url, uint16_t location ) {
      auto prod = _producers.find( producer.value );
      const auto ct = current_time_point();

      eosio::public_key producer_key{};

      std::visit( [&](auto&& auth ) {
         if( auth.keys.size() == 1 ) {
            // if the producer_authority consists of a single key, use that key in the legacy producer_key field
            producer_key = auth.keys[0].key;
         }
      }, producer_authority );

      if ( prod != _producers.end() ) {
         _producers.modify( prod, producer, [&]( producer_info& info ){
            info.producer_key       = producer_key;
            info.is_active          = true;
            info.url                = url;
            info.location           = location;
            info.producer_authority.emplace( producer_authority );
            if ( info.last_claim_time == time_point() )
               info.last_claim_time = ct;
         });

         auto prod2 = _producers2.find( producer.value );
         if ( prod2 == _producers2.end() ) {
            _producers2.emplace( producer, [&]( producer_info2& info ){
               info.owner                     = producer;
               info.last_votepay_share_update = ct;
            });
            update_total_votepay_share( ct, 0.0, prod->total_votes );
            // When introducing the producer2 table row for the first time, the producer's votes must also be accounted for in the global total_producer_votepay_share at the same time.
         }
      } else {
         _producers.emplace( producer, [&]( producer_info& info ){
            info.owner              = producer;
            info.total_votes        = 0;
            info.producer_key       = producer_key;
            info.is_active          = true;
            info.url                = url;
            info.location           = location;
            info.last_claim_time    = ct;
            info.producer_authority.emplace( producer_authority );
         });
         _producers2.emplace( producer, [&]( producer_info2& info ){
            info.owner                     = producer;
            info.last_votepay_share_update = ct;
         });
      }

   }

   void system_contract::regproducer( const name& producer, const eosio::public_key& producer_key, const std::string& url, uint16_t location ) {
      require_auth( producer );
      check( url.size() < 512, "url too long" );

      register_producer( producer, convert_to_block_signing_authority( producer_key ), url, location );
   }

   void system_contract::regproducer2( const name& producer, const eosio::block_signing_authority& producer_authority, const std::string& url, uint16_t location ) {
      require_auth( producer );
      check( url.size() < 512, "url too long" );

      std::visit( [&](auto&& auth ) {
         check( auth.is_valid(), "invalid producer authority" );
      }, producer_authority );

      register_producer( producer, producer_authority, url, location );
   }

   void system_contract::unregprod( const name& producer ) {
      require_auth( producer );

      const auto& prod = _producers.get( producer.value, "producer not found" );
      _producers.modify( prod, same_payer, [&]( producer_info& info ){
         info.deactivate();
      });
   }

   void system_contract::update_elected_producers( const block_timestamp& block_time ) {
      _gstate.last_producer_schedule_update = block_time;

      auto idx = _producers.get_index<"prototalvote"_n>();

      using value_type = std::pair<eosio::producer_authority, uint16_t>;
      const uint32_t num_standby_slots = _gstate4.num_standby_slots;
      const uint32_t active_producer_count = *_gstate4.active_producer_count;

      const uint32_t max_considered_producers = _gstate6.max_considered_producers;
      const double min_vote_threshold = _gstate6.min_producer_vote_threshold;

      // Create vector to hold producers with their weighted votes
      struct weighted_producer {
         eosio::producer_authority authority;
         uint16_t location;
         double weighted_votes;
         name producer_name;
      };
      std::vector<weighted_producer> weighted_producers;

      // Calculate weighted votes for all active producers with votes
      uint32_t processed = 0;
      for( auto it = idx.cbegin();
          it != idx.cend() &&
          it->active() &&
          it->total_votes > min_vote_threshold &&    // strict: a floor of 0.0 admits only producers with a positive vote weight
          processed < max_considered_producers;       // ← Hard limit on processing
          ++it, ++processed ) {
         double multiplier = get_bp_weight_multiplier( it->owner );
         double weighted_votes = it->total_votes * multiplier;

         weighted_producers.push_back({
            eosio::producer_authority{
               .producer_name = it->owner,
               .authority     = it->get_producer_authority()
            },
            it->location,
            weighted_votes,
            it->owner
         });
      }

      // Sort by weighted votes (descending)
      std::sort( weighted_producers.begin(), weighted_producers.end(),
         [](const weighted_producer& a, const weighted_producer& b) {
            if (a.weighted_votes == b.weighted_votes) {
               return a.producer_name < b.producer_name;  // Deterministic tie-breaker
            }
            return a.weighted_votes > b.weighted_votes;
         });

      // Select top 21 and standbys based on weighted votes
      std::vector<value_type> top_producers;
      size_t num_to_select = std::min(active_producer_count, (uint32_t)weighted_producers.size());
      top_producers.reserve(num_to_select);
      std::vector<eosio::name> standby_producers;
      standby_producers.reserve(num_standby_slots);

      for( size_t i = 0; i < weighted_producers.size(); ++i ) {
         if( i < num_to_select ) {
            top_producers.emplace_back(
               std::move(weighted_producers[i].authority),
               weighted_producers[i].location
            );
         } else if( standby_producers.size() < num_standby_slots ) {
            // check if producer is not on standbyblock list
            if( !is_disallow_standby( weighted_producers[i].producer_name ) ) {
               standby_producers.emplace_back( weighted_producers[i].producer_name );
            }
         } else {
            break;
         }
      }

      // Reconcile the standby table on every election, before the early return and even with
      // an empty list: with num_standby_slots = 0, or too few candidates, every previously
      // elected standby must be deactivated, or it keeps accruing share while standbys are
      // disabled (WCAP-SYS-2026-013).
      update_standby_producers( standby_producers );

      if( top_producers.size() == 0 ) {
         return;
      }

      /// sort by producer location
      std::sort( top_producers.begin(), top_producers.end(), [](const std::pair<eosio::producer_authority,uint16_t> &a,
                                                                const std::pair<eosio::producer_authority,uint16_t> &b) {
		 if (a.second == b.second) {
		    return a.first.producer_name < b.first.producer_name;
		 }
		 return a.second < b.second;
      });

      std::vector<eosio::producer_authority> producers;

      producers.reserve(top_producers.size());
      for( auto& item : top_producers )
         producers.push_back( std::move(item.first) );

      if( set_proposed_producers( producers ) >= 0 ) {
         _gstate.last_producer_schedule_size = static_cast<decltype(_gstate.last_producer_schedule_size)>( top_producers.size() );
      }
   }

   double stake2vote( int64_t staked ) {
      /// TODO subtract 2080 brings the large numbers closer to this decade
      double weight = int64_t( (current_time_point().sec_since_epoch() - (block_timestamp::block_timestamp_epoch / 1000)) / (seconds_per_day * 7) )  / double( 13 );
      return double(staked) * std::pow( 2, weight );
   }

   double system_contract::update_total_votepay_share( const time_point& ct,
                                                       double additional_shares_delta,
                                                       double shares_rate_delta )
   {
      double delta_total_votepay_share = 0.0;
      if( ct > _gstate3.last_vpay_state_update ) {
         delta_total_votepay_share = _gstate3.total_vpay_share_change_rate
                                       * double( (ct - _gstate3.last_vpay_state_update).count() / 1E6 );
      }

      delta_total_votepay_share += additional_shares_delta;
      if( delta_total_votepay_share < 0 && _gstate2.total_producer_votepay_share < -delta_total_votepay_share ) {
         _gstate2.total_producer_votepay_share = 0.0;
      } else {
         _gstate2.total_producer_votepay_share += delta_total_votepay_share;
      }

      if( shares_rate_delta < 0 && _gstate3.total_vpay_share_change_rate < -shares_rate_delta ) {
         _gstate3.total_vpay_share_change_rate = 0.0;
      } else {
         _gstate3.total_vpay_share_change_rate += shares_rate_delta;
      }

      _gstate3.last_vpay_state_update = ct;

      return _gstate2.total_producer_votepay_share;
   }

   double system_contract::update_producer_votepay_share( const producers_table2::const_iterator& prod_itr,
                                                          const time_point& ct,
                                                          double shares_rate,
                                                          bool reset_to_zero )
   {
      double delta_votepay_share = 0.0;
      if( shares_rate > 0.0 && ct > prod_itr->last_votepay_share_update ) {
         delta_votepay_share = shares_rate * double( (ct - prod_itr->last_votepay_share_update).count() / 1E6 ); // cannot be negative
      }

      double new_votepay_share = prod_itr->votepay_share + delta_votepay_share;
      _producers2.modify( prod_itr, same_payer, [&](auto& p) {
         if( reset_to_zero )
            p.votepay_share = 0.0;
         else
            p.votepay_share = new_votepay_share;

         p.last_votepay_share_update = ct;
      } );

      return new_votepay_share;
   }

   void system_contract::voteproducer( const name& voter_name, const name& proxy, const std::vector<name>& producers ) {
      require_auth( voter_name );
      update_votes( voter_name, proxy, producers, true );
   }

   void system_contract::update_votes( const name& voter_name, const name& proxy, const std::vector<name>& producers, bool voting ) {
      //validate input
      if ( proxy ) {
         check( producers.size() == 0, "cannot vote for producers and proxy at same time" );
         check( voter_name != proxy, "cannot proxy to self" );
      } else {
         check( producers.size() <= 30, "attempt to vote for too many producers" );
         for( size_t i = 1; i < producers.size(); ++i ) {
            check( producers[i-1] < producers[i], "producer votes must be unique and sorted" );
         }
      }

      auto voter = _voters.find( voter_name.value );
      check( voter != _voters.end(), "user must stake before they can vote" ); /// staking creates voter object
      check( !proxy || !voter->is_proxy, "account registered as a proxy is not allowed to use a proxy" );

      /**
       * The first time someone votes we calculate and set last_vote_weight. Since they cannot unstake until
       * after the chain has been activated, we can use last_vote_weight to determine that this is
       * their first vote and should consider their stake activated.
       */
      if( _gstate.thresh_activated_stake_time == time_point() && voter->last_vote_weight <= 0.0 ) {
         _gstate.total_activated_stake += voter->staked;
         if( _gstate.total_activated_stake >= min_activated_stake ) {
            _gstate.thresh_activated_stake_time = current_time_point();
         }
      }

      auto new_vote_weight = stake2vote( voter->staked );
      if( voter->is_proxy ) {
         new_vote_weight += voter->proxied_vote_weight;
      }

      std::map<name, std::pair<double, bool /*new*/> > producer_deltas;
      if ( voter->last_vote_weight > 0 ) {
         if( voter->proxy ) {
            auto old_proxy = _voters.find( voter->proxy.value );
            check( old_proxy != _voters.end(), "old proxy not found" ); //data corruption
            _voters.modify( old_proxy, same_payer, [&]( auto& vp ) {
                  vp.proxied_vote_weight -= voter->last_vote_weight;
               });
            propagate_weight_change( *old_proxy );
         } else {
            for( const auto& p : voter->producers ) {
               auto& d = producer_deltas[p];
               d.first -= voter->last_vote_weight;
               d.second = false;
            }
         }
      }

      if( proxy ) {
         auto new_proxy = _voters.find( proxy.value );
         check( new_proxy != _voters.end(), "invalid proxy specified" ); //if ( !voting ) { data corruption } else { wrong vote }
         check( !voting || new_proxy->is_proxy, "proxy not found" );
         if ( new_vote_weight >= 0 ) {
            _voters.modify( new_proxy, same_payer, [&]( auto& vp ) {
                  vp.proxied_vote_weight += new_vote_weight;
               });
            propagate_weight_change( *new_proxy );
         }
      } else {
         if( new_vote_weight >= 0 ) {
            for( const auto& p : producers ) {
               auto& d = producer_deltas[p];
               d.first += new_vote_weight;
               d.second = true;
            }
         }
      }

      const auto ct = current_time_point();
      double delta_change_rate         = 0.0;
      double total_inactive_vpay_share = 0.0;
      for( const auto& pd : producer_deltas ) {
         auto pitr = _producers.find( pd.first.value );
         if( pitr != _producers.end() ) {
            if( voting && !pitr->active() && pd.second.second /* from new set */ ) {
               check( false, ( "producer " + pitr->owner.to_string() + " is not currently registered" ).data() );
            }
            double init_total_votes = pitr->total_votes;
            _producers.modify( pitr, same_payer, [&]( auto& p ) {
               p.total_votes = non_negative_vote_weight( p.total_votes + pd.second.first );
               // WCAP-SYS-2026-007: the global takes the same raw delta and the same clamp,
               // so it can no longer carry a negative residue after every vote is withdrawn.
               // Deliberately the raw delta, not the producer's post-clamp change: that keeps
               // the published value identical to what it was until the first time it would
               // have gone negative. Nothing in the contract reads it; it is a running
               // accumulator, not a recomputed sum. Reconciling it to sum(total_votes) is a
               // separate, deferred change because off-chain consumers read the field.
               _gstate.total_producer_vote_weight = non_negative_vote_weight( _gstate.total_producer_vote_weight + pd.second.first );
               check( p.total_votes >= 0, "producer total_votes must be a non-negative number" ); //should never happen
            });
            auto prod2 = _producers2.find( pd.first.value );
            if( prod2 != _producers2.end() ) {
               const auto last_claim_plus_3days = pitr->last_claim_time + microseconds(3 * useconds_per_day);
               bool crossed_threshold       = (last_claim_plus_3days <= ct);
               bool updated_after_threshold = (last_claim_plus_3days <= prod2->last_votepay_share_update);
               // Note: updated_after_threshold implies cross_threshold

               double new_votepay_share = update_producer_votepay_share( prod2,
                                             ct,
                                             updated_after_threshold ? 0.0 : init_total_votes,
                                             crossed_threshold && !updated_after_threshold // only reset votepay_share once after threshold
                                          );

               if( !crossed_threshold ) {
                  delta_change_rate += pd.second.first;
               } else if( !updated_after_threshold ) {
                  total_inactive_vpay_share += new_votepay_share;
                  delta_change_rate -= init_total_votes;
               }
            }
         } else {
            if( pd.second.second ) {
               check( false, ( "producer " + pd.first.to_string() + " is not registered" ).data() );
            }
         }
      }

      update_total_votepay_share( ct, -total_inactive_vpay_share, delta_change_rate );

      _voters.modify( voter, same_payer, [&]( auto& av ) {
         av.last_vote_weight = new_vote_weight;
         av.producers = producers;
         av.proxy     = proxy;
      });
      update_voter_votepay_share(voter);
   }

   void system_contract::regproxy( const name& proxy, bool isproxy ) {
      require_auth( proxy );

      auto pitr = _voters.find( proxy.value );
      if ( pitr != _voters.end() ) {
         check( isproxy != pitr->is_proxy, "action has no effect" );
         check( !isproxy || !pitr->proxy, "account that uses a proxy is not allowed to become a proxy" );
         _voters.modify( pitr, same_payer, [&]( auto& p ) {
               p.is_proxy = isproxy;
            });
         propagate_weight_change( *pitr );
      } else {
         _voters.emplace( proxy, [&]( auto& p ) {
               p.owner  = proxy;
               p.is_proxy = isproxy;
            });
      }
   }

   void system_contract::voterclaim(const name owner) {
      int64_t reward = collect_voter_reward(owner);

      eosio::token::transfer_action transfer_act{ token_account, { {voters_account, active_permission}, {owner, active_permission} } };
      transfer_act.send( voters_account, owner, asset(reward, core_symbol()), "voter pay" );
   }

   void system_contract::claimgbmvote(const name owner) {
      // gbm is expired, this action does a regular voterclaim now
      voterclaim(owner);
   }

   int64_t system_contract::collect_voter_reward(const name owner) {
      require_auth(owner);
      check( !voter_claim_state_singleton( get_self(), get_self().value ).get_or_default().paused, "voter claims are paused" );

      check( _gstate.total_activated_stake >= min_activated_stake,
                    "cannot claim rewards until the chain is activated (at least 15% of all tokens participate in voting)" );

      const auto& voter = _voters.get(owner.value, "voter does not exist.");

      check(voter.unpaid_voteshare_last_updated != time_point(), "you need to vote first! unpaid_voteshare_last_updated is zero.");

      auto ct = current_time_point();

      check( ct - voter.last_claim_time > microseconds(useconds_per_day), "already claimed rewards within past day" );

      fill_buckets();
      _gstate.total_unpaid_voteshare += _gstate.total_voteshare_change_rate * double((ct - _gstate.total_unpaid_voteshare_last_updated).count() / 1E6);
      _gstate.total_unpaid_voteshare_last_updated = ct;
      // A reward is the voter's share of the total, so it is only correct while the totals are the
      // sums over the voter rows. Two states say they are not, and both are refused (fail closed)
      // rather than paid from the bucket, whatever pausevclaims says:
      // - a negative total rate. No voter has a negative rate, so this means damaged rows are
      //   still waiting for repairvoters; until then the total is short and every claim overpays.
      // - a share above the total. With the rate positive again but the repair unfinished, the
      //   total can still be smaller than one voter's share; paying it would empty the bucket.
      check( _gstate.total_voteshare_change_rate >= 0, "voter claims are paused: the total vote share rate is negative" );
      check(_gstate.total_unpaid_voteshare > 0, "no rewards available.");

      double unpaid_voteshare = voter.unpaid_voteshare + voter.unpaid_voteshare_change_rate * double((ct - voter.unpaid_voteshare_last_updated).count() / 1E6);
      check( unpaid_voteshare <= _gstate.total_unpaid_voteshare * voteshare_rounding_slack, "vote share exceeds the total vote share" );

      int64_t reward = _gstate.voters_bucket * (unpaid_voteshare / _gstate.total_unpaid_voteshare);
      check(reward > 0, "no rewards available.");

      if (reward > _gstate.voters_bucket) {
         reward = _gstate.voters_bucket;
      }

      _gstate.voters_bucket -= reward;
      _gstate.total_unpaid_voteshare -= unpaid_voteshare;
      _voters.modify(voter, same_payer, [&]( auto& v ) {
         v.unpaid_voteshare = 0;
         v.unpaid_voteshare_last_updated = ct;
         v.last_claim_time = ct;
      });

      return reward;
   }

   void system_contract::update_voter_votepay_share(const voters_table::const_iterator& voter_itr) {
      auto ct = current_time_point();
      // A row can carry a negative share or rate from before the rate was limited to the voter's
      // own stake. The voter is owed the non-negative part; drained_voteshare is what the negative
      // part took from the global total, and it is returned below. It is zero for every other row.
      double new_unpaid_voteshare = non_negative_vote_weight( voter_itr->unpaid_voteshare );
      double drained_voteshare    = non_negative_vote_weight( -voter_itr->unpaid_voteshare );
      if (voter_itr->unpaid_voteshare_last_updated != time_point() && voter_itr->unpaid_voteshare_last_updated < current_time_point()) {
         const double elapsed = double((ct - voter_itr->unpaid_voteshare_last_updated).count() / 1E6);
         new_unpaid_voteshare += non_negative_vote_weight( voter_itr->unpaid_voteshare_change_rate ) * elapsed;
         drained_voteshare    += non_negative_vote_weight( -voter_itr->unpaid_voteshare_change_rate ) * elapsed;
      }
      double new_change_rate{0};
      uint32_t min_bps_required = *_gstate4.min_bps_voting_reward;
      if(voter_itr->producers.size() >= min_bps_required || voter_itr->proxy){
         // The voter's own stake only. Weight delegated to a proxy earns for the accounts that
         // delegate it, and proxied_vote_weight stays on the row after a proxy unregisters.
         new_change_rate = stake2vote( voter_itr->staked );
      }
      double change_rate_delta = new_change_rate - voter_itr->unpaid_voteshare_change_rate;

      if (_gstate.total_unpaid_voteshare_last_updated != time_point() && _gstate.total_unpaid_voteshare_last_updated < current_time_point()) {
         _gstate.total_unpaid_voteshare += _gstate.total_voteshare_change_rate * double((ct - _gstate.total_unpaid_voteshare_last_updated).count() / 1E6);
      }

      _gstate.total_unpaid_voteshare += drained_voteshare;

      eosio::print("Calculating _gstate.total_voteshare_change_rate: ", change_rate_delta);
      _gstate.total_voteshare_change_rate += change_rate_delta;
      _gstate.total_unpaid_voteshare_last_updated = ct;

      _voters.modify(voter_itr, same_payer, [&](auto& v) {
         v.unpaid_voteshare = new_unpaid_voteshare;
         v.unpaid_voteshare_last_updated = ct;
         v.unpaid_voteshare_change_rate = new_change_rate;
      });
   }

   void system_contract::pausevclaims( bool paused ) {
      require_auth( get_self() );
      voter_claim_state_singleton( get_self(), get_self().value ).set( voter_claim_state{ paused }, get_self() );
   }

   void system_contract::repairvoters( const std::vector<name>& voters ) {
      bool repaired = false;
      for( const auto& owner : voters ) {
         auto voter = _voters.find( owner.value );
         // Skip rather than fail, so one row settled by its owner in the meantime cannot block a batch.
         if( voter == _voters.end() || ( voter->unpaid_voteshare >= 0 && voter->unpaid_voteshare_change_rate >= 0 ) ) {
            continue;
         }
         update_voter_votepay_share( voter );
         repaired = true;
      }
      check( repaired, "no damaged vote share to repair" );
   }

   void system_contract::propagate_weight_change( const voter_info& voter ) {
      check( !voter.proxy || !voter.is_proxy, "account registered as a proxy is not allowed to use a proxy" );
      double new_weight = stake2vote( voter.staked );
      if ( voter.is_proxy ) {
         new_weight += voter.proxied_vote_weight;
      }

      /// don't propagate small changes (1 ~= epsilon)
      if ( fabs( new_weight - voter.last_vote_weight ) > 1 )  {
         if ( voter.proxy ) {
            auto& proxy = _voters.get( voter.proxy.value, "proxy not found" ); //data corruption
            _voters.modify( proxy, same_payer, [&]( auto& p ) {
                  p.proxied_vote_weight += new_weight - voter.last_vote_weight;
               }
            );
            propagate_weight_change( proxy );
         } else {
            auto delta = new_weight - voter.last_vote_weight;
            const auto ct = current_time_point();
            double delta_change_rate         = 0;
            double total_inactive_vpay_share = 0;
            for ( auto acnt : voter.producers ) {
               auto& prod = _producers.get( acnt.value, "producer not found" ); //data corruption
               const double init_total_votes = prod.total_votes;
               _producers.modify( prod, same_payer, [&]( auto& p ) {
                  // WCAP-SYS-2026-007: same rule as update_votes for both values; this path
                  // (proxy weight changes) previously clamped neither.
                  p.total_votes                      = non_negative_vote_weight( p.total_votes + delta );
                  _gstate.total_producer_vote_weight = non_negative_vote_weight( _gstate.total_producer_vote_weight + delta );
               });
               auto prod2 = _producers2.find( acnt.value );
               if ( prod2 != _producers2.end() ) {
                  const auto last_claim_plus_3days = prod.last_claim_time + microseconds(3 * useconds_per_day);
                  bool crossed_threshold       = (last_claim_plus_3days <= ct);
                  bool updated_after_threshold = (last_claim_plus_3days <= prod2->last_votepay_share_update);
                  // Note: updated_after_threshold implies cross_threshold

                  double new_votepay_share = update_producer_votepay_share( prod2,
                                                ct,
                                                updated_after_threshold ? 0.0 : init_total_votes,
                                                crossed_threshold && !updated_after_threshold // only reset votepay_share once after threshold
                                             );

                  if( !crossed_threshold ) {
                     delta_change_rate += delta;
                  } else if( !updated_after_threshold ) {
                     total_inactive_vpay_share += new_votepay_share;
                     delta_change_rate -= init_total_votes;
                  }
               }
            }

            update_total_votepay_share( ct, -total_inactive_vpay_share, delta_change_rate );
         }
      }
      _voters.modify( voter, same_payer, [&]( auto& v ) {
            v.last_vote_weight = new_weight;
         }
      );
   }

   bool system_contract::verify_guilds_contract() const {
      // If kill switch is disabled, return false
      if( !_gstate6.enable_weighted_voting ) {
         return false;
      }

      // If hash list is empty, disable weighted voting (backward compatible)
      if( _gstate6.guilds_code_hashes.empty() ) {
         return false;
      }

      // Check if account exists
      if( !eosio::is_account( _gstate6.guilds_contract ) ) {
         return false;
      }

      // Get deployed contract hash
      eosio::checksum256 deployed_hash = eosio::get_code_hash( _gstate6.guilds_contract );

      // Empty hash means no code deployed
      if( deployed_hash == eosio::checksum256() ) {
         return false;
      }

      // Check if deployed hash is in our approved list
      for( const auto& approved_hash : _gstate6.guilds_code_hashes ) {
         if( deployed_hash == approved_hash ) {
            return true;
         }
      }

      return false; // Hash not in approved list
   }

   bool system_contract::verify_orng_contract() const {
      // No hash configured disallow deposits until it is
      if( _gstate7.orng_code_hashes.empty() ) {
         return false;
      }

      // Check if account exists
      if( !eosio::is_account( rng::RNG_ACCOUNT ) ) {
         return false;
      }

      // Get deployed contract hash
      eosio::checksum256 deployed_hash = eosio::get_code_hash( rng::RNG_ACCOUNT );

      // Empty hash means no code deployed
      if( deployed_hash == eosio::checksum256() ) {
         return false;
      }

      // Check if deployed hash is in our approved list
      for( const auto& approved_hash : _gstate7.orng_code_hashes ) {
         if( deployed_hash == approved_hash ) {
            return true;
         }
      }

      return false; // Hash not in approved list
   }

   double system_contract::get_bp_weight_multiplier( const name& producer ) const {
      // Verify guilds contract before reading scores
      if( !verify_guilds_contract() ) {
         return 1.0; // Fall back to 1.0x (no weighting)
      }

      // Return 1.0 if scaling factor is 0 to avoid division by zero
      if( _gstate6.bp_score_scaling_factor == 0 ) {
         return 1.0;
      }

      // Try to read from guilds contract using helper function
      auto guilds = guildsoig::get_guilds( _gstate6.guilds_contract );
      auto guild_itr = guilds.find( producer.value );

      // WCAP-SYS-2026-005: the table is another contract's data, so clamp rather than
      // reject - a throw here would fail the whole election. The default needs no clamp:
      // setbpdefscore enforces the same ceiling at write time and the live value is 1000.
      uint32_t score = _gstate6.bp_default_score;
      if( guild_itr != guilds.end() ) {
         score = std::min( guild_itr->score, max_bp_score );
      }

      return static_cast<double>(score) / static_cast<double>(_gstate6.bp_score_scaling_factor);
   }

   void system_contract::addguildhash( const eosio::checksum256& hash ) {
      require_auth( get_self() );

      // Check for duplicate before adding
      for( const auto& existing_hash : _gstate6.guilds_code_hashes ) {
         check( existing_hash != hash, "hash already exists in approved list" );
      }

      _gstate6.guilds_code_hashes.push_back( hash );
      _global6.set( _gstate6, get_self() );
   }

   void system_contract::rmguildhash( const eosio::checksum256& hash ) {
      require_auth( get_self() );

      auto it = std::find( _gstate6.guilds_code_hashes.begin(), _gstate6.guilds_code_hashes.end(), hash );
      check( it != _gstate6.guilds_code_hashes.end(), "hash not found in approved list" );

      _gstate6.guilds_code_hashes.erase( it );
      _global6.set( _gstate6, get_self() );
   }

   void system_contract::setenablewv( bool enable ) {
      require_auth( get_self() );

      _gstate6.enable_weighted_voting = enable;
      _global6.set( _gstate6, get_self() );
   }

   void system_contract::addornghash( const eosio::checksum256& hash ) {
      require_auth( get_self() );

      // Check for duplicate before adding
      for( const auto& existing_hash : _gstate7.orng_code_hashes ) {
         check( existing_hash != hash, "hash already exists in approved list" );
      }

      _gstate7.orng_code_hashes.push_back( hash );
      _global7.set( _gstate7, get_self() );
   }

   void system_contract::rmornghash( const eosio::checksum256& hash ) {
      require_auth( get_self() );

      auto it = std::find( _gstate7.orng_code_hashes.begin(), _gstate7.orng_code_hashes.end(), hash );
      check( it != _gstate7.orng_code_hashes.end(), "hash not found in approved list" );

      _gstate7.orng_code_hashes.erase( it );
      _global7.set( _gstate7, get_self() );
   }

   void system_contract::setornghash( const std::vector<eosio::checksum256>& hashes ) {
      require_auth( get_self() );

      _gstate7.orng_code_hashes = hashes;
      _global7.set( _gstate7, get_self() );
   }

} /// namespace eosiosystem
